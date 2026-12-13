#include "Tests/TestFramework.h"

#include "Core/FormatMigrator.h"
#include "Core/Guid.h"
#include "Core/JobSystem.h"
#include "Core/Memory.h"

#include <algorithm>
#include <atomic>
#include <unordered_set>
#include <vector>

using namespace Sage;

TEST(Guid_RoundTripAndParsing) {
    const Guid g = Guid::Generate();
    CHECK(g.IsValid());
    const std::string text = g.ToString();
    CHECK(text.size() == 32);
    CHECK(Guid::FromString(text) == g);
    CHECK(Guid::FromString("0123456789ABCDEF-0123456789abcdef").IsValid());   // dashes and upper case accepted
    CHECK(!Guid::FromString("not a guid").IsValid());
    CHECK(!Guid::FromString("0123").IsValid());
    CHECK(!Guid{}.IsValid());
}

TEST(Guid_Unique) {
    std::unordered_set<Guid> set;
    for (int i = 0; i < 20000; ++i) set.insert(Guid::Generate());
    CHECK(set.size() == 20000);
}

TEST(FrameAllocator_Basics) {
    FrameAllocator arena(1024);
    void* a = arena.Allocate(10, 16);
    CHECK(a != nullptr);
    CHECK(reinterpret_cast<uintptr_t>(a) % 16 == 0);
    CHECK(arena.Used() >= 10);
    CHECK(arena.Allocate(4096) == nullptr);   // does not fit
    const size_t peak = arena.PeakUsed();
    arena.Reset();
    CHECK(arena.Used() == 0);
    CHECK(arena.PeakUsed() == peak);
    CHECK(arena.Allocate(1000) != nullptr);   // space is back
}

TEST(FrameAllocator_ThreadSafe) {
    FrameAllocator arena(1 << 20);
    JobSystem jobs(4);
    std::vector<uintptr_t> pointers(2000);
    jobs.ParallelFor(2000, 16, [&](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; ++i) pointers[i] = reinterpret_cast<uintptr_t>(arena.Allocate(64, 16));
    });
    std::sort(pointers.begin(), pointers.end());
    CHECK(pointers.front() != 0);
    bool overlap = false;
    for (size_t i = 1; i < pointers.size(); ++i) overlap |= (pointers[i] - pointers[i - 1] < 64);
    CHECK(!overlap);
}

TEST(PoolAllocator_ReusesBlocks) {
    PoolAllocator pool(24, 4);
    void* a = pool.Allocate();
    void* b = pool.Allocate();
    CHECK(a != b);
    CHECK(pool.LiveBlocks() == 2);
    pool.Free(a);
    CHECK(pool.LiveBlocks() == 1);
    CHECK(pool.Allocate() == a);   // freed block is reused first
    std::vector<void*> more;
    for (int i = 0; i < 20; ++i) more.push_back(pool.Allocate());   // forces more chunks
    CHECK(pool.ChunkCount() > 1);
    for (void* p : more) pool.Free(p);
    pool.Free(a);
    pool.Free(b);
    CHECK(pool.LiveBlocks() == 0);
}

TEST(TypedPool_ConstructsAndDestroys) {
    static int alive = 0;
    struct Item { Item() { ++alive; } ~Item() { --alive; } int value = 7; };
    {
        TypedPool<Item> pool;
        Item* x = pool.Create();
        Item* y = pool.Create();
        CHECK(alive == 2 && x->value == 7);
        pool.Destroy(x);
        pool.Destroy(y);
        CHECK(alive == 0 && pool.LiveObjects() == 0);
    }
}

TEST(JobSystem_ParallelSum) {
    JobSystem jobs(4);
    const uint32_t n = 1000000;
    std::atomic<uint64_t> sum{ 0 };
    jobs.ParallelFor(n, 4096, [&](uint32_t begin, uint32_t end) {
        uint64_t local = 0;
        for (uint32_t i = begin; i < end; ++i) local += i;
        sum += local;
    });
    CHECK(sum == static_cast<uint64_t>(n) * (n - 1) / 2);
}

TEST(JobSystem_CounterAndNestedJobs) {
    JobSystem jobs(2);
    std::atomic<int> counter{ 0 };
    JobCounter outer;
    for (int i = 0; i < 50; ++i) {
        jobs.Run([&] {
            JobCounter inner;
            for (int k = 0; k < 10; ++k) jobs.Run([&] { ++counter; }, &inner);
            jobs.Wait(inner);   // waiting inside a job must not deadlock
        }, &outer);
    }
    jobs.Wait(outer);
    CHECK(counter == 500);
    CHECK(jobs.JobsExecuted() >= 550);
}

TEST(FormatMigrator_ChainsAndRejectsNewer) {
    FormatMigrator m;
    m.Register(0, [](nlohmann::json& d) { d["a"] = 1; });
    m.Register(1, [](nlohmann::json& d) { d["b"] = d["a"].get<int>() + 1; });

    nlohmann::json doc = { { "version", 0 } };
    std::string error;
    CHECK(m.Migrate(doc, 2, &error));
    CHECK(doc["version"] == 2 && doc["a"] == 1 && doc["b"] == 2);

    nlohmann::json newer = { { "version", 5 } };
    CHECK(!m.Migrate(newer, 2, &error));
    CHECK(!error.empty());

    nlohmann::json gap = { { "version", 0 } };
    FormatMigrator empty;
    CHECK(!empty.Migrate(gap, 1, &error));   // missing step

    nlohmann::json noVersion = nlohmann::json::object();
    CHECK(!m.Migrate(noVersion, 2, &error));
}
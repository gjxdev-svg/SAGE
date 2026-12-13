#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sage {

// ============================================================================
//  FrameAllocator: linear arena for per-frame scratch data. Thread-safe Allocate(),
//  O(1) Reset() once per frame. Memory is never freed individually, so only trivially
//  destructible types can live in it. Everything allocated before Reset() is invalid after it.
//  The arena shows up in Tracy's memory view as "FrameAllocator".
// ============================================================================
class FrameAllocator {
public:
    explicit FrameAllocator(size_t capacityBytes);
    ~FrameAllocator();

    FrameAllocator(const FrameAllocator&) = delete;
    FrameAllocator& operator=(const FrameAllocator&) = delete;

    // alignment must be a power of two. Returns nullptr when the arena is full.
    void* Allocate(size_t size, size_t alignment = alignof(std::max_align_t));

    template <class T, class... Args>
    T* Create(Args&&... args) {
        static_assert(std::is_trivially_destructible_v<T>, "FrameAllocator never runs destructors");
        void* p = Allocate(sizeof(T), alignof(T));
        return p ? new (p) T(std::forward<Args>(args)...) : nullptr;
    }

    template <class T>
    T* AllocateArray(size_t count) {   // uninitialized
        static_assert(std::is_trivially_destructible_v<T>, "FrameAllocator never runs destructors");
        return static_cast<T*>(Allocate(sizeof(T) * count, alignof(T)));
    }

    void Reset();

    size_t Used() const     { return m_offset.load(std::memory_order_relaxed); }
    size_t Capacity() const { return m_capacity; }
    size_t PeakUsed() const { return m_peak.load(std::memory_order_relaxed); }   // highest Used() ever seen

private:
    uint8_t*             m_base = nullptr;
    size_t               m_capacity = 0;
    std::atomic<size_t>  m_offset{ 0 };
    std::atomic<size_t>  m_peak{ 0 };
};

// ============================================================================
//  PoolAllocator: fixed-size blocks from chunks, free-list reuse. NOT thread-safe
//  (give each thread its own pool or lock around it). Chunks are named "PoolAllocator"
//  in Tracy's memory view.
// ============================================================================
class PoolAllocator {
public:
    explicit PoolAllocator(size_t blockSize, size_t blocksPerChunk = 256);
    ~PoolAllocator();

    PoolAllocator(const PoolAllocator&) = delete;
    PoolAllocator& operator=(const PoolAllocator&) = delete;

    void* Allocate();
    void  Free(void* block);

    size_t BlockSize() const  { return m_blockSize; }
    size_t LiveBlocks() const { return m_live; }
    size_t ChunkCount() const { return m_chunks.size(); }

private:
    struct FreeNode { FreeNode* next; };
    void AddChunk();

    size_t               m_blockSize;
    size_t               m_blocksPerChunk;
    size_t               m_live = 0;
    FreeNode*            m_free = nullptr;
    std::vector<void*>   m_chunks;
};

// Typed convenience over PoolAllocator (constructs / destroys objects in pool blocks).
template <class T>
class TypedPool {
public:
    explicit TypedPool(size_t blocksPerChunk = 256) : m_pool(sizeof(T), blocksPerChunk) {}
    ~TypedPool() = default;

    template <class... Args>
    T* Create(Args&&... args) { return new (m_pool.Allocate()) T(std::forward<Args>(args)...); }

    void Destroy(T* object) {
        if (!object) return;
        object->~T();
        m_pool.Free(object);
    }

    size_t LiveObjects() const { return m_pool.LiveBlocks(); }

private:
    PoolAllocator m_pool;
};

} // namespace Sage
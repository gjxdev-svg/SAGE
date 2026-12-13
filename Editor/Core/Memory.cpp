#include "Core/Memory.h"
#include "Core/Log.h"
#include "Profiler.h"

#include <algorithm>

namespace Sage {

namespace {
constexpr std::align_val_t kArenaAlignment{ 64 };
}

// ---------------------------------------------------------------------------
//  FrameAllocator
// ---------------------------------------------------------------------------
FrameAllocator::FrameAllocator(size_t capacityBytes) : m_capacity(capacityBytes) {
    m_base = static_cast<uint8_t*>(::operator new(capacityBytes, kArenaAlignment));
    SAGE_ALLOC_N(m_base, capacityBytes, "FrameAllocator");
}

FrameAllocator::~FrameAllocator() {
    SAGE_FREE_N(m_base, "FrameAllocator");
    ::operator delete(m_base, kArenaAlignment);
}

void* FrameAllocator::Allocate(size_t size, size_t alignment) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(m_base);
    size_t current = m_offset.load(std::memory_order_relaxed);

    for (;;) {
        const uintptr_t address = base + current;
        const uintptr_t aligned = (address + (alignment - 1)) & ~(static_cast<uintptr_t>(alignment) - 1);
        const size_t start = static_cast<size_t>(aligned - base);
        const size_t end   = start + size;
        if (end > m_capacity) return nullptr;

        if (m_offset.compare_exchange_weak(current, end, std::memory_order_relaxed)) {
            size_t peak = m_peak.load(std::memory_order_relaxed);
            while (end > peak && !m_peak.compare_exchange_weak(peak, end, std::memory_order_relaxed)) {}
            return m_base + start;
        }
        // 'current' was refreshed by compare_exchange_weak: retry
    }
}

void FrameAllocator::Reset() {
    m_offset.store(0, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
//  PoolAllocator
// ---------------------------------------------------------------------------
PoolAllocator::PoolAllocator(size_t blockSize, size_t blocksPerChunk)
    : m_blocksPerChunk(std::max<size_t>(blocksPerChunk, 1)) {
    const size_t align = alignof(std::max_align_t);
    blockSize = std::max(blockSize, sizeof(FreeNode));
    m_blockSize = (blockSize + align - 1) / align * align;
}

PoolAllocator::~PoolAllocator() {
    if (m_live != 0)
        SAGE_LOG_WARN("PoolAllocator destroyed with %zu live blocks", m_live);
    for (void* chunk : m_chunks) {
        SAGE_FREE_N(chunk, "PoolAllocator");
        ::operator delete(chunk);
    }
}

void PoolAllocator::AddChunk() {
    const size_t bytes = m_blockSize * m_blocksPerChunk;
    uint8_t* chunk = static_cast<uint8_t*>(::operator new(bytes));
    SAGE_ALLOC_N(chunk, bytes, "PoolAllocator");
    m_chunks.push_back(chunk);

    for (size_t i = m_blocksPerChunk; i-- > 0;) {
        auto* node = reinterpret_cast<FreeNode*>(chunk + i * m_blockSize);
        node->next = m_free;
        m_free = node;
    }
}

void* PoolAllocator::Allocate() {
    if (!m_free) AddChunk();
    FreeNode* node = m_free;
    m_free = node->next;
    ++m_live;
    return node;
}

void PoolAllocator::Free(void* block) {
    if (!block) return;
    auto* node = static_cast<FreeNode*>(block);
    node->next = m_free;
    m_free = node;
    --m_live;
}

} // namespace SageTestFramework
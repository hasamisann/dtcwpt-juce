#include "AllocationTracker.h"

#include <algorithm>
#include <cstdlib>
#if defined(_MSC_VER)
#include <malloc.h>
#endif

#if defined(DTCWPT_WRAP_LIBC_ALLOC)
extern "C" {
void* __real_malloc(std::size_t size);
void* __real_calloc(std::size_t count, std::size_t size);
void* __real_realloc(void* pointer, std::size_t size);
void __real_free(void* pointer);
int __real_posix_memalign(void** memory, std::size_t alignment, std::size_t size);
void* __real_aligned_alloc(std::size_t alignment, std::size_t size);

void* __wrap_malloc(std::size_t size);
void* __wrap_calloc(std::size_t count, std::size_t size);
void* __wrap_realloc(void* pointer, std::size_t size);
void __wrap_free(void* pointer);
int __wrap_posix_memalign(void** memory, std::size_t alignment, std::size_t size);
void* __wrap_aligned_alloc(std::size_t alignment, std::size_t size);
}
#endif

namespace {

thread_local std::size_t allocationCount = 0;
thread_local std::size_t deallocationCount = 0;
thread_local bool injectionActive = false;
thread_local std::size_t injectionTargetIndex = 0;
thread_local std::size_t injectionSeenCount = 0;
thread_local bool injectionFailed = false;

}

#if defined(DTCWPT_WRAP_LIBC_ALLOC)
extern "C" void* __wrap_malloc(std::size_t size) {
    ++allocationCount;
    return __real_malloc(size);
}

extern "C" void* __wrap_calloc(std::size_t count, std::size_t size) {
    ++allocationCount;
    return __real_calloc(count, size);
}

extern "C" void* __wrap_realloc(void* pointer, std::size_t size) {
    const bool releasesOnly = size == 0 && pointer != nullptr;
    if (!releasesOnly) {
        ++allocationCount;
    }
    void* const result = __real_realloc(pointer, size);
    if (pointer != nullptr && (releasesOnly || result != nullptr)) {
        ++deallocationCount;
    }
    return result;
}

extern "C" void __wrap_free(void* pointer) {
    if (pointer != nullptr) {
        ++deallocationCount;
    }
    __real_free(pointer);
}

extern "C" int __wrap_posix_memalign(void** memory, std::size_t alignment, std::size_t size) {
    const int result = __real_posix_memalign(memory, alignment, size);
    if (result == 0) {
        ++allocationCount;
    }
    return result;
}

extern "C" void* __wrap_aligned_alloc(std::size_t alignment, std::size_t size) {
    void* memory = __real_aligned_alloc(alignment, size);
    if (memory != nullptr) {
        ++allocationCount;
    }
    return memory;
}
#endif

namespace {

void* allocateBytes(std::size_t size, std::size_t alignment) noexcept {
    ++allocationCount;
    if (injectionActive) {
        ++injectionSeenCount;
        if (injectionSeenCount == injectionTargetIndex) {
            injectionFailed = true;
            return nullptr;
        }
    }
    const std::size_t requestedSize = size == 0 ? 1 : size;
    std::size_t effectiveAlignment = std::max(alignment, sizeof(void*));
    if ((effectiveAlignment & (effectiveAlignment - 1)) != 0) {
        std::size_t power = sizeof(void*);
        while (power < effectiveAlignment) {
            power <<= 1;
        }
        effectiveAlignment = power;
    }
#if defined(_MSC_VER)
    return _aligned_malloc(requestedSize, effectiveAlignment);
#else
    if (alignment <= alignof(std::max_align_t)) {
#if defined(DTCWPT_WRAP_LIBC_ALLOC)
        return __real_malloc(requestedSize);
#else
        return std::malloc(requestedSize);
#endif
    }
    void* memory = nullptr;
#if defined(DTCWPT_WRAP_LIBC_ALLOC)
    if (__real_posix_memalign(&memory, effectiveAlignment, requestedSize) != 0) {
        return nullptr;
    }
#else
    if (posix_memalign(&memory, effectiveAlignment, requestedSize) != 0) {
        return nullptr;
    }
#endif
    return memory;
#endif
}

void releaseBytes(void* pointer) noexcept {
    if (pointer != nullptr) {
        ++deallocationCount;
    }
#if defined(_MSC_VER)
    _aligned_free(pointer);
#elif defined(DTCWPT_WRAP_LIBC_ALLOC)
    __real_free(pointer);
#else
    std::free(pointer);
#endif
}

}

#if !defined(__cpp_sized_deallocation)
void operator delete(void* pointer, std::size_t) noexcept;
void operator delete[](void* pointer, std::size_t) noexcept;
void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept;
void operator delete[](void* pointer, std::size_t, std::align_val_t) noexcept;
#endif

void* operator new(std::size_t size) {
    void* memory = allocateBytes(size, alignof(std::max_align_t));
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void* operator new[](std::size_t size) {
    void* memory = allocateBytes(size, alignof(std::max_align_t));
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    return allocateBytes(size, alignof(std::max_align_t));
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    return allocateBytes(size, alignof(std::max_align_t));
}

void* operator new(std::size_t size, std::align_val_t alignment) {
    void* memory = allocateBytes(size, static_cast<std::size_t>(alignment));
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void* operator new[](std::size_t size, std::align_val_t alignment) {
    void* memory = allocateBytes(size, static_cast<std::size_t>(alignment));
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    return allocateBytes(size, static_cast<std::size_t>(alignment));
}

void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    return allocateBytes(size, static_cast<std::size_t>(alignment));
}

void operator delete(void* pointer) noexcept {
    releaseBytes(pointer);
}

void operator delete[](void* pointer) noexcept {
    releaseBytes(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept {
    releaseBytes(pointer);
}

void operator delete[](void* pointer, std::size_t) noexcept {
    releaseBytes(pointer);
}

void operator delete(void* pointer, const std::nothrow_t&) noexcept {
    releaseBytes(pointer);
}

void operator delete[](void* pointer, const std::nothrow_t&) noexcept {
    releaseBytes(pointer);
}

void operator delete(void* pointer, std::align_val_t) noexcept {
    releaseBytes(pointer);
}

void operator delete[](void* pointer, std::align_val_t) noexcept {
    releaseBytes(pointer);
}

void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept {
    releaseBytes(pointer);
}

void operator delete[](void* pointer, std::size_t, std::align_val_t) noexcept {
    releaseBytes(pointer);
}

void operator delete(void* pointer, std::align_val_t, const std::nothrow_t&) noexcept {
    releaseBytes(pointer);
}

void operator delete[](void* pointer, std::align_val_t, const std::nothrow_t&) noexcept {
    releaseBytes(pointer);
}

namespace dtcwpt_test {

bool tracksLibcAllocations() noexcept {
#if defined(DTCWPT_WRAP_LIBC_ALLOC)
    return true;
#else
    return false;
#endif
}

void AllocationCounter::begin() noexcept {
    startAllocationCount_ = allocationCount;
    endAllocationCount_ = startAllocationCount_;
    startDeallocationCount_ = deallocationCount;
    endDeallocationCount_ = startDeallocationCount_;
    counting_ = true;
}

void AllocationCounter::end() noexcept {
    endAllocationCount_ = allocationCount;
    endDeallocationCount_ = deallocationCount;
    counting_ = false;
}

std::size_t AllocationCounter::getAllocationCount() const noexcept {
    if (counting_) {
        return allocationCount - startAllocationCount_;
    }
    return endAllocationCount_ - startAllocationCount_;
}

std::size_t AllocationCounter::getDeallocationCount() const noexcept {
    if (counting_) {
        return deallocationCount - startDeallocationCount_;
    }
    return endDeallocationCount_ - startDeallocationCount_;
}

std::size_t AllocationCounter::getTotalHeapOperations() const noexcept {
    return getAllocationCount() + getDeallocationCount();
}

AllocationScope::AllocationScope(AllocationCounter& counter) noexcept
    : counter_(counter) {
    counter_.begin();
}

AllocationScope::~AllocationScope() {
    counter_.end();
}

ScopedAllocationFailureInjector::ScopedAllocationFailureInjector(std::size_t failOnAllocationIndex) noexcept
    : previousActive_(injectionActive)
    , previousTargetIndex_(injectionTargetIndex)
    , previousSeenCount_(injectionSeenCount)
    , previousFailed_(injectionFailed)
    , targetIndex_(failOnAllocationIndex) {
    injectionActive = true;
    injectionTargetIndex = failOnAllocationIndex;
    injectionSeenCount = 0;
    injectionFailed = false;
}

ScopedAllocationFailureInjector::~ScopedAllocationFailureInjector() {
    injectionActive = previousActive_;
    injectionTargetIndex = previousTargetIndex_;
    injectionSeenCount = previousSeenCount_;
    injectionFailed = previousFailed_;
}

bool ScopedAllocationFailureInjector::hasFailed() const noexcept {
    return injectionActive && injectionTargetIndex == targetIndex_ && injectionFailed;
}

}

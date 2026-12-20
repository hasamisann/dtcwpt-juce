#pragma once

#include <cstddef>
#include <new>

namespace dtcwpt_test {

bool tracksLibcAllocations() noexcept;

class AllocationCounter {
public:
    AllocationCounter() noexcept = default;
    ~AllocationCounter() = default;
    AllocationCounter(const AllocationCounter&) = delete;
    AllocationCounter& operator=(const AllocationCounter&) = delete;

    void begin() noexcept;
    void end() noexcept;
    std::size_t getAllocationCount() const noexcept;
    std::size_t getDeallocationCount() const noexcept;
    std::size_t getTotalHeapOperations() const noexcept;

private:
    std::size_t startAllocationCount_ = 0;
    std::size_t endAllocationCount_ = 0;
    std::size_t startDeallocationCount_ = 0;
    std::size_t endDeallocationCount_ = 0;
    bool counting_ = false;
};

class AllocationScope {
public:
    explicit AllocationScope(AllocationCounter& counter) noexcept;
    ~AllocationScope();
    AllocationScope(const AllocationScope&) = delete;
    AllocationScope& operator=(const AllocationScope&) = delete;

private:
    AllocationCounter& counter_;
};

class ScopedAllocationFailureInjector {
public:
    explicit ScopedAllocationFailureInjector(std::size_t failOnAllocationIndex) noexcept;
    ~ScopedAllocationFailureInjector();
    ScopedAllocationFailureInjector(const ScopedAllocationFailureInjector&) = delete;
    ScopedAllocationFailureInjector& operator=(const ScopedAllocationFailureInjector&) = delete;

    bool hasFailed() const noexcept;

private:
    bool previousActive_ = false;
    std::size_t previousTargetIndex_ = 0;
    std::size_t previousSeenCount_ = 0;
    bool previousFailed_ = false;
    std::size_t targetIndex_ = 0;
};

template <typename Callable>
std::size_t countAllocationsDuring(Callable&& callable) {
    AllocationCounter counter;
    counter.begin();
    try {
        callable();
    } catch (...) {
        counter.end();
        throw;
    }
    counter.end();
    return counter.getAllocationCount();
}

}

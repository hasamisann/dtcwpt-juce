#pragma once

#include <juce_core/juce_core.h>

#include <cstdlib>

namespace dtcwpt_test {

namespace detail {

inline juce::UnitTest*& activeUnitTestSlot() {
    thread_local juce::UnitTest* test = nullptr;
    return test;
}

}

class ScopedActiveUnitTest {
public:
    explicit ScopedActiveUnitTest(juce::UnitTest& test) noexcept
        : previous_(detail::activeUnitTestSlot()) {
        detail::activeUnitTestSlot() = &test;
    }

    ~ScopedActiveUnitTest() {
        detail::activeUnitTestSlot() = previous_;
    }

    ScopedActiveUnitTest(const ScopedActiveUnitTest&) = delete;
    ScopedActiveUnitTest& operator=(const ScopedActiveUnitTest&) = delete;

private:
    juce::UnitTest* const previous_;
};

inline juce::UnitTest* requireActiveUnitTest() {
    juce::UnitTest* test = detail::activeUnitTestSlot();
    if (test == nullptr) {
        std::abort();
    }
    return test;
}

inline void expect(bool condition, const juce::String& message = juce::String()) {
    requireActiveUnitTest()->expect(condition, message);
}

template <typename ValueType>
inline void expectEquals(ValueType actual, ValueType expected, const juce::String& message = juce::String()) {
    requireActiveUnitTest()->expectEquals(actual, expected, message);
}

template <typename ValueType>
inline void expectWithinAbsoluteError(ValueType actual, ValueType expected, ValueType tolerance,
                                      const juce::String& message = juce::String()) {
    requireActiveUnitTest()->expectWithinAbsoluteError(actual, expected, tolerance, message);
}

}

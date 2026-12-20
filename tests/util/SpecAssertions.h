#pragma once

#include <juce_core/juce_core.h>

#include <cstdlib>

namespace dtcwpt_test {

inline juce::UnitTest*& activeUnitTest() {
    thread_local juce::UnitTest* test = nullptr;
    return test;
}

inline juce::UnitTest* requireActiveUnitTest() {
    juce::UnitTest* test = activeUnitTest();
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

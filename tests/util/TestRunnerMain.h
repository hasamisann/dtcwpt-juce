#pragma once

#include <juce_core/juce_core.h>

#include <iostream>

namespace dtcwpt_test {

struct TestRunnerOptions {
    bool passesAreLogged = true;
    juce::String categoryFilter;
    bool matchNameBySubstring = false;
};

inline int runRegisteredUnitTests(int argc, char* argv[], const TestRunnerOptions& options) {
    juce::String testName = "*";
    for (int index = 1; index + 1 < argc; ++index) {
        const juce::String argument(argv[index]);
        if (argument == "--test" || argument == "-t") {
            testName = juce::String(argv[index + 1]);
            break;
        }
    }

    juce::UnitTestRunner runner;
    runner.setPassesAreLogged(options.passesAreLogged);

    if (options.matchNameBySubstring) {
        juce::Array<juce::UnitTest*> selected;
        for (auto* test : juce::UnitTest::getAllTests()) {
            if (!options.categoryFilter.isEmpty() && test->getCategory() != options.categoryFilter) {
                continue;
            }
            if (testName == "*" || test->getName().contains(testName)) {
                selected.add(test);
            }
        }
        runner.runTests(selected, 42);
    } else if (testName == "*") {
        juce::Array<juce::UnitTest*> selected;
        for (auto* test : juce::UnitTest::getAllTests()) {
            selected.add(test);
        }
        runner.runTests(selected, 42);
    } else {
        runner.runTestsWithName(testName, 42);
    }

    int totalPasses = 0;
    int totalFailures = 0;
    for (int index = 0; index < runner.getNumResults(); ++index) {
        auto* result = runner.getResult(index);
        if (result == nullptr) {
            continue;
        }
        totalPasses += result->passes;
        totalFailures += result->failures;
        if (result->failures > 0) {
            std::cout << "[FAIL] " << result->unitTestName.toStdString()
                      << " / " << result->subcategoryName.toStdString()
                      << " (passes=" << result->passes
                      << " failures=" << result->failures << ")" << std::endl;
            for (const auto& message : result->messages) {
                std::cout << "       " << message.toStdString() << std::endl;
            }
        }
    }

    std::cout << "Total assertions: " << (totalPasses + totalFailures) << std::endl;
    std::cout << "Passed: " << totalPasses << std::endl;
    std::cout << "Failed: " << totalFailures << std::endl;

    return totalFailures == 0 && totalPasses > 0 && runner.getNumResults() > 0 ? 0 : 1;
}

inline int runRegisteredUnitTests(int argc, char* argv[]) {
    return runRegisteredUnitTests(argc, argv, TestRunnerOptions{});
}

}

cmake_minimum_required(VERSION 3.22)
project(dtcwpt_tests VERSION 0.2.0 LANGUAGES C CXX)

# The build and ctest commands select Release with --config and -C, which single-config generators ignore;
# without a default they would compile the tests and benchmarks unoptimised.
get_property(DTCWPT_TESTS_IS_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(PROJECT_IS_TOP_LEVEL AND NOT DTCWPT_TESTS_IS_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type for single-config generators" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
    message(STATUS "CMAKE_BUILD_TYPE is not set; defaulting to Release")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/FindOrFetchJUCE.cmake)

if(NOT TARGET dtcwpt)
    juce_add_module(../dtcwpt)
endif()

enable_testing()

function(dtcwpt_configure_console_target target)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/tests/Release"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/tests/Debug"
    )
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8)
    endif()
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endfunction()

juce_add_console_app(dtcwpt_core_tests PRODUCT_NAME "DT-CWPT Core Specification Tests")
dtcwpt_configure_console_target(dtcwpt_core_tests)
target_sources(dtcwpt_core_tests
    PRIVATE
        core_main.cpp
        core/CoreTopologyContractTests.cpp
        core/CoreReconstructionAndLatencyTests.cpp
        core/CoreFrequencyAndAnalyticSignalTests.cpp
        core/CoreStreamingInvarianceTests.cpp
        core/CoreBandProcessorAndComplexTests.cpp
        core/CoreSidechainSyncTests.cpp
        core/CoreLifecycleAndRealtimeSafetyTests.cpp
        util/AllocationTracker.cpp
        util/SignalLab.cpp
        util/TopologyFixtures.cpp
)
target_link_libraries(dtcwpt_core_tests
    PRIVATE
        dtcwpt
        juce::juce_core
        juce::juce_audio_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
add_test(NAME dtcwpt_core_tests COMMAND dtcwpt_core_tests)

juce_add_console_app(dtcwpt_benchmarks PRODUCT_NAME "DT-CWPT Core Benchmarks")
dtcwpt_configure_console_target(dtcwpt_benchmarks)
target_sources(dtcwpt_benchmarks
    PRIVATE
        bench_main.cpp
        bench/CoreBenchmarks.cpp
        util/SignalLab.cpp
        util/TopologyFixtures.cpp
)
target_link_libraries(dtcwpt_benchmarks
    PRIVATE
        dtcwpt
        juce::juce_core
        juce::juce_audio_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

set_tests_properties(dtcwpt_core_tests PROPERTIES TIMEOUT 600)

if(UNIX AND NOT APPLE AND NOT "${CMAKE_C_FLAGS} ${CMAKE_CXX_FLAGS} ${CMAKE_EXE_LINKER_FLAGS}" MATCHES "sanitize=[^ ]*(address|thread|memory|leak|realtime)")
    target_compile_definitions(dtcwpt_core_tests PRIVATE DTCWPT_WRAP_LIBC_ALLOC=1)
    target_link_options(dtcwpt_core_tests PRIVATE
        "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=posix_memalign,--wrap=aligned_alloc"
    )
endif()

message(STATUS "")
message(STATUS "DT-CWPT Tests Configuration:")
message(STATUS "  Version: ${PROJECT_VERSION}")
message(STATUS "  C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "  Build Type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Generator: ${CMAKE_GENERATOR}")
message(STATUS "")

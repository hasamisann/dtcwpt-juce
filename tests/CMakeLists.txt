cmake_minimum_required(VERSION 3.22)
project(dtcwpt_tests VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/FindOrFetchJUCE.cmake)

execute_process(
    COMMAND ${CMAKE_COMMAND} -E compare_files
        ${CMAKE_CURRENT_SOURCE_DIR}/../sample_plugins/dtcwpt-morph/SpectrumDataBridge.h
        ${CMAKE_CURRENT_SOURCE_DIR}/../sample_plugins/dtcwpt-gate/SpectrumDataBridge.h
    RESULT_VARIABLE spectrum_header_compare
)
if(NOT spectrum_header_compare EQUAL 0)
    message(FATAL_ERROR "SpectrumDataBridge.h differs between dtcwpt-morph and dtcwpt-gate")
endif()

execute_process(
    COMMAND ${CMAKE_COMMAND} -E compare_files
        ${CMAKE_CURRENT_SOURCE_DIR}/../sample_plugins/dtcwpt-morph/SpectrumDataBridge.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../sample_plugins/dtcwpt-gate/SpectrumDataBridge.cpp
    RESULT_VARIABLE spectrum_source_compare
)
if(NOT spectrum_source_compare EQUAL 0)
    message(FATAL_ERROR "SpectrumDataBridge.cpp differs between dtcwpt-morph and dtcwpt-gate")
endif()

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

juce_add_console_app(dtcwpt_plugin_tests PRODUCT_NAME "DT-CWPT Plugin Specification Tests")
dtcwpt_configure_console_target(dtcwpt_plugin_tests)
target_sources(dtcwpt_plugin_tests
    PRIVATE
        plugin_main.cpp
        plugins/RealtimePrimitivesSpecTests.cpp
        plugins/PluginMathAndPersistenceSpecTests.cpp
        plugins/MorphProcessorSpecTests.cpp
        plugins/GateProcessorSpecTests.cpp
        stubs/MorphAudioProcessorStubs.cpp
        stubs/GateAudioProcessorStubs.cpp
        ../sample_plugins/dtcwpt-morph/MorphAudioProcessor.cpp
        ../sample_plugins/dtcwpt-morph/MorphBandProcessor.cpp
        ../sample_plugins/dtcwpt-gate/SpectrumDataBridge.cpp
        ../sample_plugins/dtcwpt-gate/GateAudioProcessor.cpp
        ../sample_plugins/dtcwpt-gate/GateBandProcessor.cpp
        ../sample_plugins/dtcwpt-gate/gui/GateGuiFrequencyMapping.cpp
        util/AllocationTracker.cpp
        util/SignalLab.cpp
        util/TopologyFixtures.cpp
)
set_source_files_properties(
    ../sample_plugins/dtcwpt-morph/MorphAudioProcessor.cpp
    PROPERTIES COMPILE_DEFINITIONS "JucePlugin_Name=\"DT-CWPT Morph\""
)
set_source_files_properties(
    ../sample_plugins/dtcwpt-gate/GateAudioProcessor.cpp
    PROPERTIES COMPILE_DEFINITIONS "JucePlugin_Name=\"DT-CWPT Gate\""
)
target_include_directories(dtcwpt_plugin_tests
    PRIVATE
        ../sample_plugins/dtcwpt-morph
        ../sample_plugins/dtcwpt-morph/gui
        ../sample_plugins/dtcwpt-gate
        ../sample_plugins/dtcwpt-gate/gui
        ../sample_plugins/common
)
target_compile_definitions(dtcwpt_plugin_tests
    PRIVATE
        JucePlugin_IsSynth=0
        JucePlugin_WantsMidiInput=0
        JucePlugin_ProducesMidiOutput=0
        JucePlugin_IsMidiEffect=0
)
target_link_libraries(dtcwpt_plugin_tests
    PRIVATE
        dtcwpt
        juce::juce_core
        juce::juce_audio_basics
        juce::juce_audio_processors
        juce::juce_dsp
        juce::juce_gui_basics
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)
add_test(NAME dtcwpt_plugin_tests COMMAND dtcwpt_plugin_tests)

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

set_tests_properties(dtcwpt_core_tests dtcwpt_plugin_tests PROPERTIES TIMEOUT 600)

if(UNIX AND NOT APPLE AND NOT "${CMAKE_C_FLAGS} ${CMAKE_CXX_FLAGS} ${CMAKE_EXE_LINKER_FLAGS}" MATCHES "sanitize=[^ ]*(address|thread|memory)")
    foreach(target dtcwpt_core_tests dtcwpt_plugin_tests)
        target_compile_definitions(${target} PRIVATE DTCWPT_WRAP_LIBC_ALLOC=1)
        target_link_options(${target} PRIVATE
            "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=posix_memalign,--wrap=aligned_alloc"
        )
    endforeach()
endif()

message(STATUS "")
message(STATUS "DT-CWPT Tests Configuration:")
message(STATUS "  Version: ${PROJECT_VERSION}")
message(STATUS "  C++ Standard: ${CMAKE_CXX_STANDARD}")
message(STATUS "  Build Type: ${CMAKE_BUILD_TYPE}")
message(STATUS "  Generator: ${CMAKE_GENERATOR}")
message(STATUS "")

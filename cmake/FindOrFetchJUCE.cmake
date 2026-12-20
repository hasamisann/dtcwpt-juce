if(TARGET juce::juce_core)
    return()
endif()

if(NOT DEFINED DTCWPT_REPO_ROOT)
    get_filename_component(DTCWPT_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

if(NOT TARGET juce::juce_core AND NOT JUCE_FOUND)
    find_package(JUCE QUIET)
endif()

if(NOT TARGET juce::juce_core AND NOT JUCE_FOUND)
    if(EXISTS "${DTCWPT_REPO_ROOT}/JUCE/CMakeLists.txt")
        message(STATUS "Using JUCE from local checkout at ${DTCWPT_REPO_ROOT}/JUCE")
        add_subdirectory("${DTCWPT_REPO_ROOT}/JUCE" "${CMAKE_BINARY_DIR}/JUCE_build")
    else()
        message(STATUS "JUCE not found locally. Downloading via FetchContent...")
        include(FetchContent)
        FetchContent_Declare(
            JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG 8.0.18-security
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(JUCE)
    endif()
else()
    message(STATUS "Using system-installed JUCE")
endif()

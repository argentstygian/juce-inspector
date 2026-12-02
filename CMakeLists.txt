cmake_minimum_required(VERSION 3.25)

project(juce_inspector VERSION 0.1.0 LANGUAGES C CXX)

# As a dependency (add_subdirectory or FetchContent_MakeAvailable), this only defines jinspect_add().
# The app must make JUCE available first.
include(${CMAKE_CURRENT_LIST_DIR}/jinspect.cmake)

if(NOT PROJECT_IS_TOP_LEVEL)
    return()
endif()

# ---------------------------------------------------------------------------
# Built on its own: the example app. JUCE is downloaded at configure time; to use a JUCE checkout
# you already have, configure with -DFETCHCONTENT_SOURCE_DIR_JUCE=<path to JUCE>.
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

include(FetchContent)

FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.17-security
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(JUCE)

add_subdirectory(example)

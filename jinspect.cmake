# jinspect: a debug-only GUI inspector for JUCE apps. See README.md next to this file.
#
#   include(path/to/juce-inspector/jinspect.cmake)   # after JUCE is available
#   jinspect_add(<target> [CONFIGS <config>...])
#
# Links the jinspect module into <target> and defines JINSPECT_ENABLED to 1 in the listed
# configurations (default: Debug) and 0 in all others. With 0 the module compiles to nothing and
# Inspector is an empty inline stub, so app code needs no #if around creating one.
# Pass CONFIGS NONE to keep the module linked (so includes still resolve) but never enable it.

# Cached, so jinspect_add still finds the module when this file was included from a subdirectory
# (as FetchContent_MakeAvailable does) and the function is called from the parent.
set(_JINSPECT_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL "jinspect module location")

function(jinspect_add target)
    cmake_parse_arguments(PARSE_ARGV 1 JINSPECT "" "" "CONFIGS")

    if(NOT JINSPECT_CONFIGS)
        set(JINSPECT_CONFIGS Debug)
    endif()

    if(NOT TARGET jinspect)
        juce_add_module("${_JINSPECT_DIR}/jinspect")
    endif()

    target_link_libraries(${target} PRIVATE jinspect)

    if(JINSPECT_CONFIGS STREQUAL "NONE")
        target_compile_definitions(${target} PRIVATE JINSPECT_ENABLED=0)
    else()
        list(JOIN JINSPECT_CONFIGS "," _configs)
        target_compile_definitions(${target} PRIVATE "JINSPECT_ENABLED=$<IF:$<CONFIG:${_configs}>,1,0>")
    endif()
endfunction()

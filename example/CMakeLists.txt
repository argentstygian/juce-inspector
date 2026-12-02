# A small notes app that shows how an app wires up the inspector, and gives smoke-test.ps1
# something to drive.
juce_add_gui_app(jinspect_example
    PRODUCT_NAME "jinspect example"
    COMPANY_NAME "jinspect"
    VERSION ${PROJECT_VERSION})

target_sources(jinspect_example PRIVATE Main.cpp)

target_compile_definitions(jinspect_example PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:jinspect_example,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:jinspect_example,JUCE_VERSION>")

target_link_libraries(jinspect_example PRIVATE
    juce::juce_gui_basics
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

if(MSVC)
    target_compile_options(jinspect_example PRIVATE /utf-8)
endif()

# Live in Debug, compiled out of Release.
jinspect_add(jinspect_example)

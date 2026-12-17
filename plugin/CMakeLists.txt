juce_add_plugin(VocalPlugin
    PRODUCT_NAME             "${VOCAL_PRODUCT_NAME}"
    COMPANY_NAME             "${VOCAL_COMPANY_NAME}"
    COMPANY_WEBSITE          "${VOCAL_COMPANY_WEBSITE}"
    BUNDLE_ID                "com.plugincompany.vocal"
    PLUGIN_MANUFACTURER_CODE ${VOCAL_MANUFACTURER_CODE}
    PLUGIN_CODE              ${VOCAL_PLUGIN_CODE}
    VERSION                  ${PROJECT_VERSION}
    FORMATS                  VST3
    # ARA 2 plug-ins must be audio effects: hosts only attach ARA to audio
    # tracks/clips, and an instrument has no audio input (docs/PLAN.md, Q1).
    IS_SYNTH                 FALSE
    NEEDS_MIDI_INPUT         FALSE
    NEEDS_MIDI_OUTPUT        FALSE
    IS_MIDI_EFFECT           FALSE
    IS_ARA_EFFECT            TRUE
    ARA_TRANSFORMATION_FLAGS kARAPlaybackTransformationNoChanges
    VST3_CATEGORIES          Fx
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD  FALSE)

file(GLOB_RECURSE VOCAL_PLUGIN_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
target_sources(VocalPlugin PRIVATE ${VOCAL_PLUGIN_SOURCES})
target_include_directories(VocalPlugin PRIVATE src)

target_compile_definitions(VocalPlugin PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    VOCAL_WITH_SIDECHAIN=$<BOOL:${VOCAL_SIDECHAIN_BUS}>
    VOCAL_VERSION_STRING="${PROJECT_VERSION}")

target_link_libraries(VocalPlugin
    PRIVATE
        vocal::core
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Development tool: editor screenshot with synthetic data (not shipped).
# Compiles the plug-in sources directly into a console app.
option(VOCAL_BUILD_DEV_TOOLS "Build development tools (editor snapshot)" OFF)
if(VOCAL_BUILD_DEV_TOOLS)
    juce_add_console_app(EditorSnapshot PRODUCT_NAME "EditorSnapshot")
    target_sources(EditorSnapshot PRIVATE ${CMAKE_SOURCE_DIR}/tools/editor_snapshot.cpp ${CMAKE_SOURCE_DIR}/tools/ara_library.cpp ${VOCAL_PLUGIN_SOURCES})
    target_include_directories(EditorSnapshot PRIVATE src)
    # Same JucePlugin_* configuration as the plug-in itself.
    target_compile_definitions(EditorSnapshot PRIVATE $<TARGET_PROPERTY:VocalPlugin,COMPILE_DEFINITIONS>)
    target_link_libraries(EditorSnapshot PRIVATE
        vocal::core juce::juce_audio_utils juce::juce_dsp juce_ara_sdk
        juce::juce_recommended_config_flags)
endif()

# Plug-in level tests (state, migration, latency, host behaviour). Like the
# snapshot tool, a console app built from the plug-in sources.
if(VOCAL_BUILD_TESTS)
    juce_add_console_app(VocalPluginTests PRODUCT_NAME "VocalPluginTests")
    target_sources(VocalPluginTests PRIVATE tests/PluginTests.cpp ${CMAKE_SOURCE_DIR}/tools/ara_library.cpp ${VOCAL_PLUGIN_SOURCES})
    target_include_directories(VocalPluginTests PRIVATE src)
    target_compile_definitions(VocalPluginTests PRIVATE $<TARGET_PROPERTY:VocalPlugin,COMPILE_DEFINITIONS>)
    target_link_libraries(VocalPluginTests PRIVATE
        vocal::core juce::juce_audio_utils juce::juce_dsp juce_ara_sdk Catch2::Catch2
        juce::juce_recommended_config_flags)
    add_test(NAME VocalPluginTests COMMAND VocalPluginTests)
endif()

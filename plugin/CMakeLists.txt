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

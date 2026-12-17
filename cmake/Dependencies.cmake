# All third-party code is fetched at configure time at pinned versions.
# To use a local checkout instead (offline builds), pass for example
#   -DFETCHCONTENT_SOURCE_DIR_JUCE=C:/src/JUCE
#   -DFETCHCONTENT_SOURCE_DIR_ARA_SDK=C:/src/ARA_SDK
include(FetchContent)
set(FETCHCONTENT_QUIET ON)

if(VOCAL_BUILD_TESTS)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG        v3.7.1
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
endif()

if(VOCAL_BUILD_PLUGIN)
    # ARA SDK 2.2 (Apache-2.0). Only the API and library submodules are needed.
    FetchContent_Declare(ARA_SDK
        GIT_REPOSITORY https://github.com/Celemony/ARA_SDK.git
        GIT_TAG        releases/2.2.0
        GIT_SHALLOW    TRUE
        GIT_SUBMODULES ARA_API ARA_Library)
    FetchContent_MakeAvailable(ARA_SDK)   # no CMakeLists in the SDK: this only downloads it

    # JUCE 8 (AGPLv3 / commercial: see docs/PLAN.md, risk 4). Bundles the VST3 SDK.
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.10
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
    juce_set_ara_sdk_path("${ara_sdk_SOURCE_DIR}")
endif()

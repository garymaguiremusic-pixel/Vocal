cmake_minimum_required(VERSION 3.25)

project(Vocal VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Product identity: change these once to rename the plug-in (see docs/PLAN.md, Q2).
set(VOCAL_PRODUCT_NAME   "Vocal"       CACHE STRING "Plug-in name shown in hosts")
set(VOCAL_COMPANY_NAME   "PluginCompany" CACHE STRING "Company name shown in hosts")
set(VOCAL_COMPANY_WEBSITE "https://example.com" CACHE STRING "Company website (required by ARA factory)")
set(VOCAL_MANUFACTURER_CODE "Vcmp"     CACHE STRING "4-char manufacturer code (one upper-case letter)")
set(VOCAL_PLUGIN_CODE    "Vocl"        CACHE STRING "4-char plug-in code (one upper-case letter)")

option(VOCAL_BUILD_PLUGIN "Build the JUCE VST3/ARA plug-in" ON)
option(VOCAL_BUILD_TESTS  "Build the vocalcore unit tests"  ON)
# The ARA SDK test host only negotiates one input bus, so ARA lifecycle tests
# build with this OFF. Shipping builds keep it ON (real-time rider sidechain).
option(VOCAL_SIDECHAIN_BUS "Declare the sidechain input bus" ON)

# At the top level, so `ctest` in the build directory finds every test.
if(VOCAL_BUILD_TESTS)
    enable_testing()
endif()

include(cmake/Warnings.cmake)
include(cmake/Dependencies.cmake)

add_subdirectory(core)

if(VOCAL_BUILD_PLUGIN)
    add_subdirectory(plugin)
endif()

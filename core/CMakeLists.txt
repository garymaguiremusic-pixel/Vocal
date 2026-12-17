# vocalcore: all DSP, analysis and edit-model code. Standard C++20 only:
# no JUCE, no GUI, no OS headers, so it is unit-testable on any platform.
file(GLOB_RECURSE VOCALCORE_SOURCES CONFIGURE_DEPENDS src/*.cpp)
file(GLOB_RECURSE VOCALCORE_HEADERS CONFIGURE_DEPENDS include/vocalcore/*.h)

add_library(vocalcore STATIC ${VOCALCORE_SOURCES} ${VOCALCORE_HEADERS})
add_library(vocal::core ALIAS vocalcore)
target_include_directories(vocalcore PUBLIC include)
target_compile_features(vocalcore PUBLIC cxx_std_20)
vocal_set_warnings(vocalcore)
if(MSVC)
    target_compile_definitions(vocalcore PUBLIC _USE_MATH_DEFINES NOMINMAX)
endif()

find_package(Threads REQUIRED)
target_link_libraries(vocalcore PUBLIC Threads::Threads)

if(VOCAL_BUILD_TESTS)
    enable_testing()
    file(GLOB VOCALCORE_TESTS CONFIGURE_DEPENDS tests/*.cpp)
    add_executable(vocalcore_tests ${VOCALCORE_TESTS})
    target_link_libraries(vocalcore_tests PRIVATE vocalcore Catch2::Catch2WithMain)
    vocal_set_warnings(vocalcore_tests)
    include(Catch)
    catch_discover_tests(vocalcore_tests)
endif()

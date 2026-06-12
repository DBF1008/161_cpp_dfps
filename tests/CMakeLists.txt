cmake_minimum_required(VERSION 3.14)
project(dfps_tests CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
)
# Prevent GTest from overriding our compiler/linker options on Windows
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

set(SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../source)

add_executable(input_listener_test
    test_input_listener.cpp
    test_support.cpp
)

target_compile_definitions(input_listener_test PRIVATE UNIT_TEST)

target_include_directories(input_listener_test PRIVATE
    ${SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty/spdlog
)

target_link_libraries(input_listener_test PRIVATE
    GTest::gtest
    GTest::gtest_main
    pthread
)

# Host-compatible flags: enable RTTI (GTest requires it), no ARM64-specific flags
target_compile_options(input_listener_test PRIVATE -frtti)

include(GoogleTest)
gtest_discover_tests(input_listener_test)

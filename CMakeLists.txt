cmake_minimum_required(VERSION 3.4.1)

project(dfps)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/runnable)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/runnable)

add_subdirectory(thirdparty)
add_subdirectory(source)

# ---------------------------------------------------------------------------
# Host-only regression test (not built when cross-compiling for Android)
# ---------------------------------------------------------------------------
if(NOT CMAKE_CROSSCOMPILING)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_EXTENSIONS OFF)
    add_executable(dfps_test_topapp test/test_topapp_detect.cpp)
    target_include_directories(dfps_test_topapp PRIVATE source)
    enable_testing()
    add_test(NAME topapp_detect COMMAND dfps_test_topapp)
endif()

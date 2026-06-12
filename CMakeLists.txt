cmake_minimum_required(VERSION 3.4.1)

project(dfps)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/runnable)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/runnable)

add_subdirectory(thirdparty)
add_subdirectory(source)

option(DFPS_BUILD_TESTS "Build dfps host-side regression tests" OFF)
if(DFPS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()

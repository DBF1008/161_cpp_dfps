cmake_minimum_required(VERSION 3.4.1)

project(dfps)

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/runnable)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/runnable)

add_subdirectory(thirdparty)
add_subdirectory(source)

# Host-side unit tests. Off by default so the Android cross-build (build.sh) is
# unaffected; enable with -DDFPS_BUILD_TESTS=ON on a host toolchain.
option(DFPS_BUILD_TESTS "Build host-side unit tests" OFF)
if(DFPS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

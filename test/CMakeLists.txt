# Host-side regression tests for dfps. These are independent of the Android NDK
# cross-compile in build.sh and exercise the platform-independent logic.
#
#   cmake -S test -B test/build && cmake --build test/build && ./test/build/offscreen_decider_test
#
cmake_minimum_required(VERSION 3.13)
project(dfps_tests CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(offscreen_decider_test
    offscreen_decider_test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../source/modules/offscreen_decider.cpp
)
target_include_directories(offscreen_decider_test PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../source)
target_compile_options(offscreen_decider_test PRIVATE -Wall -Werror)

enable_testing()
add_test(NAME offscreen_decider_test COMMAND offscreen_decider_test)

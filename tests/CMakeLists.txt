cmake_minimum_required(VERSION 3.13)

# Pure host-side unit tests. These exercise logic that has no Android/NDK
# dependency, so they build and run with an ordinary host compiler.

add_executable(topapp_switch_detector_test topapp_switch_detector_test.cpp)
set_target_properties(topapp_switch_detector_test PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_include_directories(topapp_switch_detector_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
target_compile_options(topapp_switch_detector_test PRIVATE -Wall -Wextra)
add_test(NAME topapp_switch_detector COMMAND topapp_switch_detector_test)

# Host-side regression tests. Excluded from the Android packaging build (which
# only builds the "dfps" target); enable with -DDFPS_BUILD_TESTS=ON for a host
# build, then run with ctest or by invoking the test binary directly.

add_executable(brightness_policy_test brightness_policy_test.cpp)
target_include_directories(brightness_policy_test PRIVATE ${CMAKE_SOURCE_DIR}/source)
set_target_properties(brightness_policy_test PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
add_test(NAME brightness_policy_test COMMAND brightness_policy_test)

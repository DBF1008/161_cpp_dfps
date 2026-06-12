# Host-side regression tests for dfps.
#
# These are built only when DFPS_BUILD_TESTS=ON so the Android cross-build driven
# by build.sh (which builds the `dfps` target) is never affected. They run on the
# host kernel against ordinary temp files and need neither root nor Android.
#
# Usage:
#   cmake -S . -B build-host -DDFPS_BUILD_TESTS=ON
#   cmake --build build-host --target inotify_recovery_test
#   ctest --test-dir build-host --output-on-failure

find_package(Threads REQUIRED)

add_executable(inotify_recovery_test
    inotify_recovery_test.cpp
    ${CMAKE_SOURCE_DIR}/source/utils/inotify.cpp
    ${CMAKE_SOURCE_DIR}/source/utils/atrace.c
)
target_compile_features(inotify_recovery_test PRIVATE cxx_std_17)
target_include_directories(inotify_recovery_test PRIVATE
    ${CMAKE_SOURCE_DIR}/source
    ${CMAKE_SOURCE_DIR}/thirdparty/spdlog
)
target_link_libraries(inotify_recovery_test PRIVATE Threads::Threads)

add_test(NAME inotify_recovery COMMAND inotify_recovery_test)

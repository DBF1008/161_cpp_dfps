/*
 * Copyright (C) 2021-2022 Matt Yang
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Regression tests for the low-brightness protection of the dynamic refresh-rate
// switcher. These guard the fix for stale brightness sampling: after a wake-up or
// a brightness change the switcher used to reuse a cached verdict for up to one
// sampling interval, so it would either fail to drop the refresh rate (should
// drop but doesn't) or fail to pin it (should pin but doesn't).
//
// The harness is intentionally dependency-free (no Android, no test framework) so
// it builds and runs on any host with a C++17 compiler:
//   g++ -std=c++17 -I ../source brightness_policy_test.cpp -o bptest && ./bptest

#include "modules/brightness_policy.h"
#include <cstdio>

namespace {

int g_failures = 0;
int g_checks = 0;

void Check(bool cond, const char *expr, const char *file, int line) {
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::printf("  FAIL %s:%d  %s\n", file, line, expr);
    }
}

#define CHECK(cond) Check((cond), #cond, __FILE__, __LINE__)

// Mirrors the production idle-path decision so the end-to-end scenarios read the
// same way the switcher behaves: optionally resample, then pick the rate.
int DecideIdleHz(bool force, bool leftActive, double elapsedS, double intervalS, bool &cachedLow, int sampledBrightness,
                 int threshold, int idleHz, int activeHz) {
    if (BrightnessPolicy::ShouldResampleBrightness(force, leftActive, elapsedS, intervalS)) {
        cachedLow = BrightnessPolicy::IsLowBrightness(sampledBrightness, threshold);
    }
    return BrightnessPolicy::SelectIdleHz(cachedLow, idleHz, activeHz);
}

constexpr double kInterval = 10.0;
constexpr int kThreshold = 8;
constexpr int kIdleHz = 60;
constexpr int kActiveHz = 120;

// --- resample-decision unit checks ------------------------------------------

void TestResampleTriggers() {
    std::printf("TestResampleTriggers\n");
    // Wake-up / top-app switch: a forced switch always resamples, even when the
    // periodic interval has not elapsed. (Old code only checked the interval.)
    CHECK(BrightnessPolicy::ShouldResampleBrightness(true, false, 0.0, kInterval) == true);
    // Active->idle edge (e.g. releasing the brightness slider) always resamples.
    CHECK(BrightnessPolicy::ShouldResampleBrightness(false, true, 0.0, kInterval) == true);
    // Steady idle within the interval and with no transition: keep the cache, so
    // we do not thrash the sysfs read on every unrelated event.
    CHECK(BrightnessPolicy::ShouldResampleBrightness(false, false, 3.0, kInterval) == false);
    // Periodic catch-all once the interval is exceeded.
    CHECK(BrightnessPolicy::ShouldResampleBrightness(false, false, 11.0, kInterval) == true);
    // Boundary: exactly at the interval does not resample (strict greater-than).
    CHECK(BrightnessPolicy::ShouldResampleBrightness(false, false, 10.0, kInterval) == false);
}

void TestLowBrightnessThreshold() {
    std::printf("TestLowBrightnessThreshold\n");
    CHECK(BrightnessPolicy::IsLowBrightness(0, kThreshold) == true);
    CHECK(BrightnessPolicy::IsLowBrightness(kThreshold - 1, kThreshold) == true);
    // At or above the threshold is not "low" (strict less-than).
    CHECK(BrightnessPolicy::IsLowBrightness(kThreshold, kThreshold) == false);
    CHECK(BrightnessPolicy::IsLowBrightness(kThreshold + 1, kThreshold) == false);
    CHECK(BrightnessPolicy::IsLowBrightness(255, kThreshold) == false);
}

void TestRateSelection() {
    std::printf("TestRateSelection\n");
    // Low brightness suppresses dynamic switching by pinning to the active rate.
    CHECK(BrightnessPolicy::SelectIdleHz(true, kIdleHz, kActiveHz) == kActiveHz);
    // Normal brightness allows dropping to the idle rate.
    CHECK(BrightnessPolicy::SelectIdleHz(false, kIdleHz, kActiveHz) == kIdleHz);
}

// --- end-to-end scenarios from the bug report -------------------------------

void TestWakeupHighBrightnessDropsRate() {
    std::printf("TestWakeupHighBrightnessDropsRate (should-drop-but-doesn't)\n");
    // Before sleep the verdict was "low" (cached true). On wake the screen is
    // bright again, only 1s after the last sample. The forced wake switch must
    // resample and let the rate drop to idle. Old code kept the stale verdict and
    // wrongly pinned to the active rate.
    bool cachedLow = true;
    int hz = DecideIdleHz(/*force=*/true, /*leftActive=*/false, /*elapsedS=*/1.0, kInterval, cachedLow,
                          /*sampledBrightness=*/200, kThreshold, kIdleHz, kActiveHz);
    CHECK(cachedLow == false);
    CHECK(hz == kIdleHz);
}

void TestSliderToLowPinsRate() {
    std::printf("TestSliderToLowPinsRate (should-pin-but-doesn't)\n");
    // The verdict was "not low" (cached false). The user drags brightness down to
    // a low value; releasing the slider is an active->idle edge, only 2s after the
    // last sample. The edge must resample and pin to the active rate. Old code kept
    // the stale verdict and wrongly dropped to the idle rate.
    bool cachedLow = false;
    int hz = DecideIdleHz(/*force=*/false, /*leftActive=*/true, /*elapsedS=*/2.0, kInterval, cachedLow,
                          /*sampledBrightness=*/3, kThreshold, kIdleHz, kActiveHz);
    CHECK(cachedLow == true);
    CHECK(hz == kActiveHz);
}

void TestSteadyIdleKeepsCache() {
    std::printf("TestSteadyIdleKeepsCache (throttle preserved)\n");
    // With no wake, no interaction, and within the interval, the cached verdict is
    // intentionally kept: in practice a brightness change is always accompanied by
    // a forced switch or an active->idle edge, so this throttle avoids needless
    // sysfs reads on unrelated events.
    bool cachedLow = false;
    int hz = DecideIdleHz(/*force=*/false, /*leftActive=*/false, /*elapsedS=*/2.0, kInterval, cachedLow,
                          /*sampledBrightness=*/3, kThreshold, kIdleHz, kActiveHz);
    CHECK(cachedLow == false);
    CHECK(hz == kIdleHz);
}

} // namespace

int main() {
    TestResampleTriggers();
    TestLowBrightnessThreshold();
    TestRateSelection();
    TestWakeupHighBrightnessDropsRate();
    TestSliderToLowPinsRate();
    TestSteadyIdleKeepsCache();

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    if (g_failures == 0) {
        std::printf("ALL PASSED\n");
        return 0;
    }
    std::printf("FAILED\n");
    return 1;
}

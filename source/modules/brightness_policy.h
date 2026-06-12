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

#pragma once

// Pure, dependency-free decision helpers for the low-brightness protection of the
// dynamic refresh-rate switcher. These are intentionally free of any Android /
// sysfs dependency so the behaviour can be exercised by host-side regression
// tests (see test/brightness_policy_test.cpp).
//
// Why this exists:
//   The idle refresh-rate decision depends on a cached "low brightness" verdict.
//   That verdict used to be refreshed only on a fixed time interval, so right
//   after a screen wake-up or a brightness change the switcher kept reusing a
//   stale verdict: it would either fail to drop the refresh rate when it should,
//   or fail to pin it when it should. Brightness almost always changes together
//   with either a forced switch (wake-up / top-app switch) or an active->idle
//   transition (the user just finished interacting, e.g. dragging the brightness
//   slider). ShouldResampleBrightness() forces a fresh sample on exactly those
//   transitions while keeping the periodic interval as a catch-all.

namespace BrightnessPolicy {

// Decide whether the screen brightness should be sampled again before making an
// idle refresh-rate decision.
//   force      - a context change forced the switch (wake-up, top-app switch, ...)
//   leftActive - transitioning from the active state back to idle (the user just
//                finished interacting, e.g. releasing the brightness slider)
//   elapsedS   - seconds since the last brightness sample
//   intervalS  - periodic catch-all resample interval, in seconds
inline bool ShouldResampleBrightness(bool force, bool leftActive, double elapsedS, double intervalS) {
    return force || leftActive || elapsedS > intervalS;
}

// A brightness strictly below the configured threshold counts as "low".
inline bool IsLowBrightness(int brightness, int minBrightness) { return brightness < minBrightness; }

// Pick the idle refresh rate. When the brightness is low the dynamic switching is
// suppressed by pinning to the active rate; otherwise the idle rate is used.
inline int SelectIdleHz(bool lowBrightness, int idleHz, int activeHz) { return lowBrightness ? activeHz : idleHz; }

} // namespace BrightnessPolicy

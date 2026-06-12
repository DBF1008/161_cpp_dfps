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

#include <cstdint>

// Pure offscreen detection state machine.
//
// Replaces the old single-threshold check (restricted_task_count > 10) which
// was easily fooled by lock-screen animations, persistent background services,
// or cgroup layout variations across Android versions.
//
// Three defence layers:
//   1. Hysteresis  – separate enter/exit thresholds so the count must drop
//                    significantly before we leave offscreen, and must rise
//                    well above the old level before we enter it.
//   2. Stability   – require STABLE_CNT consecutive confirming samples before
//                    accepting a state transition, filtering transient spikes.
//   3. Top-app veto – when top-app has active tasks the screen is definitively
//                     on; any offscreen candidate is suppressed.
//
// The struct is intentionally free of any platform dependency so it can be
// exercised in a standalone unit test.
struct OffscreenDetector {
    // Hysteresis thresholds
    static constexpr int ENTER_THR = 20; // restricted count must exceed to consider offscreen
    static constexpr int EXIT_THR = 8;   // restricted count must fall below to leave offscreen

    // Number of consecutive confirming samples required before flipping state.
    // CgroupListener publishes the restricted list roughly every 80 ms, so
    // STABLE_CNT = 3 gives ~240 ms of filtering – enough to absorb lock-screen
    // animation spikes without making real offscreen detection feel sluggish.
    static constexpr int STABLE_CNT = 3;

    // If top-app has more tasks than this, the screen is considered on
    // regardless of the restricted count.  Set to 0 to disable the veto
    // (e.g. before any top-app sample has arrived).
    static constexpr int TOPAPP_VETO_THR = 3;

    bool isOffscreen = false;
    int stableCount = 0;        // consecutive samples in the "enter" or "exit" direction
    int topappNr = 0;           // latest top-app task count
    bool topappValid = false;   // false until the first top-app sample arrives

    // Feed a new restricted-cgroup task count.
    // Returns true when isOffscreen has *changed* (caller should publish).
    bool Update(int restrictedNr) {
        // --- Top-app veto: if top-app is clearly active, force on-screen ---
        if (topappValid && topappNr > TOPAPP_VETO_THR) {
            stableCount = 0;
            if (isOffscreen) {
                isOffscreen = false;
                return true;
            }
            return false;
        }

        if (!isOffscreen) {
            // Currently on-screen – look for sustained evidence of offscreen
            if (restrictedNr > ENTER_THR) {
                if (++stableCount >= STABLE_CNT) {
                    isOffscreen = true;
                    stableCount = 0;
                    return true;
                }
            } else {
                stableCount = 0;
            }
        } else {
            // Currently offscreen – look for sustained evidence of on-screen
            if (restrictedNr < EXIT_THR) {
                if (++stableCount >= STABLE_CNT) {
                    isOffscreen = false;
                    stableCount = 0;
                    return true;
                }
            } else {
                stableCount = 0;
            }
        }

        return false;
    }
};

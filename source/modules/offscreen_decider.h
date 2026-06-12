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

// Pure, side-effect-free state machine that decides whether the screen is off.
//
// The number of tasks parked in the "restricted" cpuset is only a hint: it spikes
// transiently during lock-screen animation and its baseline differs across ROMs /
// Android versions / persistent background services. Relying on a single hard
// threshold therefore mis-reads a bright screen as offscreen. This decider hardens
// that hint with three independent mechanisms:
//   - hysteresis  : separate enter/exit thresholds with a deadband, so a count
//                   hovering around the boundary does not flip-flop;
//   - debounce    : a candidate flip must persist for a window before it is
//                   committed, filtering transient animation spikes;
//   - input guard : recent user input (touch / button) means the screen is on,
//                   which overrides the count and defeats steady-state false
//                   positives that debounce alone cannot.
//
// All timestamps are monotonic microseconds in the caller's clock (GetNowTs()).
// The class never reads sysfs or schedules timers itself; callers feed it
// observations and act on the returned Decision, which keeps it deterministic and
// unit-testable with synthetic timelines.
class OffscreenDecider {
public:
    struct Params {
        int enterTaskNr = 24;               // count >= enter  -> candidate offscreen
        int exitTaskNr = 8;                 // count <= exit   -> candidate onscreen (deadband between)
        int64_t offDebounceUs = 700 * 1000; // sustain offscreen candidate this long before committing
        int64_t onDebounceUs = 120 * 1000;  // sustain onscreen candidate this long before committing (fast wake)
        int64_t inputGuardUs = 800 * 1000;  // user input within this window forces onscreen
    };

    struct Decision {
        bool changed = false;      // confirmed state flipped -> caller should publish
        bool offscreen = false;    // current confirmed state
        bool timerPending = false; // a candidate flip is awaiting debounce
        int64_t timerAtUs = 0;     // absolute ts at which to re-evaluate when timerPending
    };

    OffscreenDecider();
    explicit OffscreenDecider(const Params &p);

    // Observe a user-input edge (touch press/release or button) at nowUs.
    Decision OnInput(int64_t nowUs);
    // Observe the restricted-cpuset task count at nowUs.
    Decision OnTaskCount(int count, int64_t nowUs);
    // The debounce timer (or a periodic re-check) fired at nowUs.
    Decision OnTimer(int64_t nowUs);

    bool Offscreen(void) const;

private:
    enum class State { ON, OFF };

    Decision Evaluate(int64_t nowUs);

    Params p_;
    State state_;            // confirmed, published state
    State candidate_;        // hysteresis-filtered target state
    int lastCount_;          // most recent observed restricted task count
    int64_t lastInputUs_;    // ts of most recent user input
    int64_t pendingSinceUs_; // ts the candidate started differing from state_
    bool pending_;           // a candidate flip is awaiting debounce
    bool haveCount_;         // lastCount_ is valid
    bool haveInput_;         // lastInputUs_ is valid
};

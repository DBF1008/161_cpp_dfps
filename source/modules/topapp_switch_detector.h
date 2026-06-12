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

#include "cobridge_type.h"
#include <cstddef>

// Decides, from successive snapshots of the top-app cpuset task list, whether
// the foreground application has switched.
//
// dfps used to decide "the foreground app may have changed" purely from the
// magnitude of the change in the *number* of tasks in the top-app cpuset. That
// heuristic silently fails whenever two foreground apps have a similar thread
// count, and on desktop<->app / split-screen transitions, because the net task
// count barely moves. When it does not trip, the expensive top-app package
// lookup is skipped, so the per-app refresh-rate rule keeps targeting the
// previous app.
//
// A real foreground switch instead *replaces the membership* of the top-app
// cpuset: the previous app's threads leave and the new app's threads enter.
// This detector looks at which pids entered/left rather than at the net count,
// so a switch is caught regardless of how similar the two apps' thread counts
// are. The check is intentionally biased towards reporting a switch: a false
// positive only costs one redundant package lookup (which then confirms the
// same app and changes nothing), whereas a false negative leaves the wrong rule
// applied -- exactly the defect being fixed.
class TopappSwitchDetector {
public:
    // Minimum number of pids that must enter or leave the top-app cpuset to be
    // treated as a switch by absolute count. Large enough to ignore ordinary
    // same-app thread churn, small enough that any real app -- which brings in a
    // whole process' worth of threads -- clears it. This also covers the
    // split-screen "add" case, where the previous app stays resident but a new
    // app's threads enter (so nothing leaves).
    static constexpr std::size_t kMembershipChangeMin = 10;

    // Returns whether moving from the previous set of top-app pids to the
    // current set looks like a foreground app switch rather than same-app churn.
    static bool IsSwitch(const PidSet &prev, const PidSet &cur) {
        // Nothing tracked yet (boot, screen wake, first subscriber): treat the
        // first non-empty snapshot as a switch so the app is resolved once.
        if (prev.empty()) {
            return !cur.empty();
        }

        std::size_t left = 0; // pids that were in prev but are no longer in cur
        for (auto pid : prev) {
            if (cur.count(pid) == 0) {
                ++left;
            }
        }
        std::size_t entered = 0; // pids in cur that were not in prev
        for (auto pid : cur) {
            if (prev.count(pid) == 0) {
                ++entered;
            }
        }

        // (1) Sizeable absolute membership change. Catches ordinary switches
        //     (old app leaves AND new app enters) and the split-screen "add"
        //     case (new app enters while the old app stays resident).
        if (left + entered >= kMembershipChangeMin) {
            return true;
        }
        // (2) At least half of the previous app's threads left. Scale-invariant,
        //     so it still catches switches between apps that each have only a
        //     handful of threads (absolute change stays small), and the
        //     split-screen "remove" case.
        if (left * 2 >= prev.size()) {
            return true;
        }
        return false;
    }

    // Feeds the latest top-app task list and reports whether it indicates a
    // foreground app switch. The tracked membership is updated on every call --
    // including non-switch snapshots -- so that incremental thread churn cannot
    // accumulate into a spurious switch.
    bool Update(const PidList &cur) {
        PidSet curSet(cur.begin(), cur.end());
        bool sw = IsSwitch(prev_, curSet);
        prev_ = std::move(curSet);
        return sw;
    }

private:
    PidSet prev_;
};

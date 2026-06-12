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
#include <set>
#include <vector>

// ---------------------------------------------------------------------------
// Detection timing constants
// ---------------------------------------------------------------------------

// Debounce after a high-confidence (PID-set) trigger -- app switch is almost
// certain, so we only wait long enough for the new app's threads to settle.
constexpr int64_t TOPAPP_QUICK_CHECK_DELAY_MS = 300;

// Legacy debounce after a low-confidence (count-delta) trigger -- keeps the
// old safety margin when we fall back to the count-based path.
constexpr int64_t TOPAPP_SLOW_CHECK_DELAY_MS = 800;

// Periodic safety-net poll interval.  Even when the cpuset task file is quiet
// (e.g. similar thread counts between two foreground apps), this guarantees
// the top-app package name is re-verified within this window.
constexpr int64_t TOPAPP_PERIODIC_POLL_MS = 2000;

// Minimum wall-clock gap between two dumpsys invocations, to avoid spamming
// the ActivityManager when the cpuset file is being rewritten rapidly.
constexpr int64_t TOPAPP_MIN_DUMPSYS_INTERVAL_MS = 200;

// Jaccard-distance threshold that separates the "quick" path from the "slow"
// path.  Values above this indicate that the PID sets are substantially
// different and an app switch is very likely.
constexpr double TOPAPP_JACCARD_QUICK_THRESHOLD = 0.5;

// Absolute count-delta threshold for the slow (count-based) fallback path.
// Kept from the original implementation; only used when the PID-set path
// does not trigger.
constexpr int TOPAPP_COUNT_DIFF_SLOW = 10;

// ---------------------------------------------------------------------------
// Pure helpers (no platform dependencies -- safe to call from host tests)
// ---------------------------------------------------------------------------

inline std::set<int> ToPidSet(const std::vector<int> &pl) {
    return std::set<int>(pl.begin(), pl.end());
}

// Jaccard distance between two PID sets.
//   0.0  = identical sets
//   1.0  = completely disjoint sets
// Both-empty case returns 0.0 (no change).
inline double CalcJaccardDistance(const std::set<int> &a, const std::set<int> &b) {
    if (a.empty() && b.empty()) {
        return 0.0;
    }
    if (a.empty() || b.empty()) {
        return 1.0;
    }

    size_t intersectionSize = 0;
    auto ia = a.begin();
    auto ib = b.begin();
    while (ia != a.end() && ib != b.end()) {
        if (*ia < *ib) {
            ++ia;
        } else if (*ib < *ia) {
            ++ib;
        } else {
            ++intersectionSize;
            ++ia;
            ++ib;
        }
    }

    size_t unionSize = a.size() + b.size() - intersectionSize;
    if (unionSize == 0) {
        return 0.0;
    }
    return 1.0 - static_cast<double>(intersectionSize) / static_cast<double>(unionSize);
}

// Result of comparing an incoming PID set against the last confirmed set.
struct PidSetDiff {
    double jaccardDistance; // 0.0 .. 1.0
    int    countDelta;      // |new| - |old|, signed
    bool   quickTrigger;    // true when Jaccard >= threshold
};

inline PidSetDiff ComparePidSets(const std::set<int> &newSet, const std::set<int> &oldSet) {
    PidSetDiff d{};
    d.jaccardDistance = CalcJaccardDistance(newSet, oldSet);
    d.countDelta      = static_cast<int>(newSet.size()) - static_cast<int>(oldSet.size());
    d.quickTrigger    = d.jaccardDistance >= TOPAPP_JACCARD_QUICK_THRESHOLD;
    return d;
}

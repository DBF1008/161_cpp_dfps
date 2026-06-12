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

// Regression test for foreground app switch detection.
//
// Reproduces the cases that the old "net top-app task count delta" heuristic
// mishandled (which left the per-app refresh-rate rule stuck on the previous
// app) and asserts the membership-based detector handles them, while still
// ignoring ordinary same-app thread churn. Pure host test: depends only on the
// detector header, no Android/NDK/CoBridge.

#include "modules/topapp_switch_detector.h"

#include <cstdio>

namespace {

int g_checks = 0;
int g_failures = 0;

void Expect(bool actual, bool expected, const char *name, int line) {
    ++g_checks;
    if (actual == expected) {
        std::printf("[ ok ] %s\n", name);
    } else {
        ++g_failures;
        std::printf("[FAIL] %s: expected %s, got %s (line %d)\n", name, expected ? "switch" : "no-switch",
                    actual ? "switch" : "no-switch", line);
    }
}

#define EXPECT_SWITCH(actual, name) Expect((actual), true, (name), __LINE__)
#define EXPECT_NO_SWITCH(actual, name) Expect((actual), false, (name), __LINE__)

// Contiguous pid range [start, start + count).
PidList Range(int start, int count) {
    PidList v;
    v.reserve(count);
    for (int i = 0; i < count; ++i) {
        v.push_back(start + i);
    }
    return v;
}

PidList Concat(PidList a, const PidList &b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

PidSet Set(const PidList &l) { return PidSet(l.begin(), l.end()); }

// --- Pure predicate (IsSwitch) cases -------------------------------------

void TestPurePredicate() {
    // First non-empty snapshot resolves the app once (boot / wake / first sub).
    EXPECT_SWITCH(TopappSwitchDetector::IsSwitch(Set({}), Set(Range(1000, 30))), "first population is a switch");
    EXPECT_NO_SWITCH(TopappSwitchDetector::IsSwitch(Set({}), Set({})), "empty stays empty");

    // Ordinary same-app churn: a few threads come and go -> not a switch.
    EXPECT_NO_SWITCH(
        TopappSwitchDetector::IsSwitch(Set(Range(1000, 40)), Set(Concat(Range(1000, 37), Range(1100, 3)))),
        "same app, small thread churn");

    // Core defect: two apps with near-identical thread counts. Net count delta
    // is tiny (1), so the old heuristic skipped the lookup and kept the old
    // rule; membership is fully replaced, so it must be a switch.
    EXPECT_SWITCH(TopappSwitchDetector::IsSwitch(Set(Range(1000, 30)), Set(Range(2000, 31))),
                  "switch between apps with similar thread counts");

    // Worst case for the old heuristic: identical thread counts (net delta 0).
    EXPECT_SWITCH(TopappSwitchDetector::IsSwitch(Set(Range(1000, 25)), Set(Range(2000, 25))),
                  "switch between apps with identical thread counts");

    // Desktop (launcher) -> app, disjoint membership.
    EXPECT_SWITCH(TopappSwitchDetector::IsSwitch(Set(Range(3000, 18)), Set(Range(4000, 22))),
                  "desktop to app switch");

    // Split-screen: a second app's threads enter while the first stays resident
    // (nothing leaves) -> caught by the absolute membership-change rule.
    EXPECT_SWITCH(TopappSwitchDetector::IsSwitch(Set(Range(1000, 40)), Set(Concat(Range(1000, 40), Range(2000, 35)))),
                  "split-screen add");

    // Split-screen: one app leaves, the other stays -> caught as well.
    EXPECT_SWITCH(TopappSwitchDetector::IsSwitch(Set(Concat(Range(1000, 40), Range(2000, 35))), Set(Range(2000, 35))),
                  "split-screen remove");

    // Tiny apps: absolute change (8) is below the threshold, but every previous
    // thread left -> the scale-invariant "half left" rule still flags a switch.
    EXPECT_SWITCH(TopappSwitchDetector::IsSwitch(Set(Range(1000, 4)), Set(Range(2000, 4))),
                  "switch between tiny apps (fraction rule)");

    // Tiny app, single-thread churn must not be mistaken for a switch.
    EXPECT_NO_SWITCH(
        TopappSwitchDetector::IsSwitch(Set(Range(1000, 8)), Set(Concat(Range(1000, 7), Range(1100, 1)))),
        "tiny app, single thread churn");
}

// --- Stateful sequence (Update) cases ------------------------------------

void TestStatefulSequence() {
    TopappSwitchDetector det;
    EXPECT_SWITCH(det.Update(Range(1000, 30)), "seq: initial app resolves");
    EXPECT_NO_SWITCH(det.Update(Range(1000, 30)), "seq: identical snapshot is idempotent");
    EXPECT_NO_SWITCH(det.Update(Concat(Range(1000, 29), Range(1100, 1))), "seq: churn does not trip");
    // Equal-count switch right after churn: the baseline tracked the churn, and
    // the disjoint membership still flags the switch (old heuristic: delta ~0).
    EXPECT_SWITCH(det.Update(Range(2000, 30)), "seq: equal-count switch after churn");

    // Dedicated net-zero sequence proving count-delta blindness is fixed.
    TopappSwitchDetector net;
    EXPECT_SWITCH(net.Update(Range(5000, 20)), "net: first app");
    EXPECT_SWITCH(net.Update(Range(6000, 20)), "net: switch with zero count delta");
    EXPECT_NO_SWITCH(net.Update(Range(6000, 20)), "net: same app again");
}

} // namespace

int main() {
    TestPurePredicate();
    TestStatefulSequence();

    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    if (g_failures != 0) {
        std::printf("RESULT: FAILED (%d)\n", g_failures);
        return 1;
    }
    std::printf("RESULT: PASSED\n");
    return 0;
}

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

// Regression tests for OffscreenDecider — the screen-off detection logic.
//
// These reproduce the field failures that motivated the rewrite and lock in the
// fixed behaviour:
//   - lock-screen animation must NOT cause a false offscreen (debounce),
//   - a high restricted-cpuset baseline from persistent background services or a
//     different cgroup layout must NOT cause a false offscreen while the user is
//     present (input correlation),
//   - genuine screen-off is still detected,
//   - unlock recovers the normal refresh rate quickly (no multi-second lag),
//   - counts hovering at the threshold do not flip-flop (hysteresis).
//
// The decider is pure, so this builds and runs on the host with no Android deps.

#include "modules/offscreen_decider.h"
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

namespace {

constexpr int64_t ms(int64_t v) { return v * 1000; }

// Faithfully simulates how OffscreenMonitor drives the decider on-device: a single
// pending timer slot (one DelayedWorker handle) that is re-armed whenever a
// decision is timerPending and fires OnTimer at the scheduled time. A decision
// that is not timerPending does not cancel an already-armed timer, mirroring the
// adapter (a stale timer simply triggers a harmless re-evaluation).
class Sim {
public:
    explicit Sim(const OffscreenDecider::Params &p) : dec_(p) {}

    void Input(int64_t t) {
        AdvanceTo(t);
        Handle(dec_.OnInput(t), t);
    }
    void Count(int c, int64_t t) {
        AdvanceTo(t);
        Handle(dec_.OnTaskCount(c, t), t);
    }
    void Drain(void) {
        while (timerArmed_) {
            int64_t ft = timerAtUs_;
            timerArmed_ = false;
            Handle(dec_.OnTimer(ft), ft);
        }
    }

    bool Offscreen(void) const { return dec_.Offscreen(); }
    bool EverOffscreen(void) const {
        for (const auto &c : changes_) {
            if (c.second) {
                return true;
            }
        }
        return false;
    }
    int NumChanges(void) const { return static_cast<int>(changes_.size()); }
    int64_t LastChangeTs(void) const { return changes_.back().first; }
    bool LastChangeOffscreen(void) const { return changes_.back().second; }

private:
    void Handle(const OffscreenDecider::Decision &d, int64_t now) {
        if (d.changed) {
            changes_.emplace_back(now, d.offscreen);
        }
        if (d.timerPending) {
            timerArmed_ = true;
            timerAtUs_ = d.timerAtUs;
        }
    }
    void AdvanceTo(int64_t t) {
        while (timerArmed_ && timerAtUs_ <= t) {
            int64_t ft = timerAtUs_;
            timerArmed_ = false;
            Handle(dec_.OnTimer(ft), ft);
        }
    }

    OffscreenDecider dec_;
    std::vector<std::pair<int64_t, bool>> changes_;
    int64_t timerAtUs_ = 0;
    bool timerArmed_ = false;
};

int g_failed = 0;

void Check(bool cond, const char *what) {
    if (!cond) {
        std::printf("    [FAIL] %s\n", what);
        ++g_failed;
    }
}

void Banner(const char *name, int failedBefore) {
    std::printf("%s %s\n", (g_failed == failedBefore) ? "[PASS]" : "[FAIL]", name);
}

// A bright, lightly-loaded screen: the restricted cpuset stays small forever.
void TestSteadyOn(void) {
    int b = g_failed;
    OffscreenDecider::Params p;
    Sim s(p);
    for (int64_t t = 0; t <= ms(5000); t += ms(200)) {
        s.Count(3, t);
    }
    s.Drain();
    Check(!s.EverOffscreen(), "steady low count never reports offscreen");
    Check(!s.Offscreen(), "ends onscreen");
    Check(s.NumChanges() == 0, "no state changes");
    Banner("SteadyOn", b);
}

// Lock-screen animation briefly shuffles tasks into restricted, then they leave
// again before the debounce window elapses. Must not register as offscreen.
void TestLockAnimationTransient(void) {
    int b = g_failed;
    OffscreenDecider::Params p;
    Sim s(p);
    s.Count(4, ms(0));
    s.Count(40, ms(100));
    s.Count(4, ms(300));
    s.Drain();
    Check(!s.EverOffscreen(), "transient spike during lock animation does not commit offscreen");
    Check(!s.Offscreen(), "ends onscreen");
    Banner("LockAnimationTransient", b);
}

// The display really turned off: a large restricted population sustained past the
// debounce window with no user input -> offscreen, committed exactly at the window.
void TestGenuineScreenOff(void) {
    int b = g_failed;
    OffscreenDecider::Params p;
    Sim s(p);
    s.Count(4, ms(0));
    s.Count(40, ms(100));
    s.Drain();
    Check(s.Offscreen(), "sustained high restricted count reports offscreen");
    Check(s.NumChanges() == 1, "exactly one transition");
    Check(s.LastChangeOffscreen(), "transition is to offscreen");
    Check(s.LastChangeTs() == ms(100) + p.offDebounceUs, "committed exactly after offDebounce window");
    Banner("GenuineScreenOff", b);
}

// A ROM/layout that keeps many tasks in restricted, or a persistent background
// service, while the user is actively interacting. Input correlation must keep it
// onscreen; once the user leaves, genuine offscreen is still detected.
void TestPersistentBgService(void) {
    int b = g_failed;
    OffscreenDecider::Params p;
    Sim s(p);
    for (int64_t t = 0; t <= ms(3000); t += ms(200)) {
        s.Input(t);
        s.Count(30, t);
    }
    Check(!s.EverOffscreen(), "high baseline with periodic input never reports offscreen");
    Check(!s.Offscreen(), "still onscreen while user is present");
    int duringInteraction = s.NumChanges();
    Check(duringInteraction == 0, "no transitions during interaction");

    int64_t tLeave = ms(3000) + p.inputGuardUs + ms(50);
    s.Count(30, tLeave);
    s.Drain();
    Check(s.Offscreen(), "after user leaves, sustained high count still detects offscreen");
    Banner("PersistentBgService", b);
}

// Unlock: while offscreen, a touch/button edge restores the screen quickly. The
// old code waited 4000ms; the fix must recover within the small onDebounce window.
void TestUnlockFastRecovery(void) {
    int b = g_failed;
    OffscreenDecider::Params p;
    Sim s(p);
    s.Count(4, ms(0));
    s.Count(40, ms(100));
    s.Drain();
    Check(s.Offscreen(), "offscreen established");
    Check(s.NumChanges() == 1, "one transition to offscreen");

    int64_t tWake = ms(5000);
    s.Input(tWake);
    s.Drain();
    Check(!s.Offscreen(), "screen returns on shortly after user input");
    Check(s.NumChanges() == 2, "second transition back to onscreen");
    int64_t latency = s.LastChangeTs() - tWake;
    Check(latency <= p.onDebounceUs, "recovery within the onDebounce window");
    Check(latency < ms(4000), "recovery far faster than the previous 4000ms delay");
    Banner("UnlockFastRecovery", b);
}

// Counts oscillating strictly inside the enter/exit deadband must not flip the
// state, in either direction.
void TestHysteresisNoFlap(void) {
    int b = g_failed;
    OffscreenDecider::Params p;
    const int deadband[] = {12, 20, 15, 23, 9, 18};

    Sim on(p);
    on.Count(5, ms(0));
    int64_t t = ms(200);
    for (int v : deadband) {
        on.Count(v, t);
        t += ms(200);
    }
    on.Drain();
    Check(!on.EverOffscreen(), "deadband counts do not push onscreen -> offscreen");
    Check(!on.Offscreen(), "stays onscreen across the deadband");

    Sim off(p);
    off.Count(40, ms(0));
    off.Drain();
    Check(off.Offscreen(), "offscreen established for the from-off check");
    int afterCommit = off.NumChanges();
    t = ms(2000);
    for (int v : deadband) {
        off.Count(v, t);
        t += ms(200);
    }
    off.Drain();
    Check(off.Offscreen(), "deadband counts do not push offscreen -> onscreen");
    Check(off.NumChanges() == afterCommit, "no extra transitions across the deadband");
    Banner("HysteresisNoFlap", b);
}

} // namespace

int main(void) {
    TestSteadyOn();
    TestLockAnimationTransient();
    TestGenuineScreenOff();
    TestPersistentBgService();
    TestUnlockFastRecovery();
    TestHysteresisNoFlap();

    if (g_failed == 0) {
        std::printf("\nAll offscreen-decider regression checks passed.\n");
        return 0;
    }
    std::printf("\n%d offscreen-decider regression check(s) FAILED.\n", g_failed);
    return 1;
}

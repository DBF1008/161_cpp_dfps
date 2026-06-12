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

// Host-runnable regression tests for the input-device tracking / poll-refresh
// chain (source/utils/input_track.h). These guard three defects that caused
// dfps to mishandle touchpad / mouse / key hot-plug and driver switching:
//
//   #1 add/remove events were replayed forever (queues never cleared)
//   #2 the polling thread processed duplicate / stale fds (a single fd was
//      inserted into every free poll slot)
//   #3 the pressed-state aggregate never converged after a multi-key device
//      was removed, leaving the refresh rate stuck at "active"
//
// Each test below fails against the pre-fix logic and passes after the fix.
//
// Build & run:
//   g++ -std=c++17 -Wall -Wextra -Isource tests/input_track_test.cpp -o /tmp/input_track_test && /tmp/input_track_test
// or simply: bash tests/run_tests.sh

#include "utils/input_track.h"

#include <cstdio>
#include <string>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        ++g_checks;                                                                                                    \
        if (!(cond)) {                                                                                                 \
            ++g_failures;                                                                                              \
            std::printf("  FAIL [%s:%d] %s\n", __FILE__, __LINE__, #cond);                                            \
        }                                                                                                              \
    } while (0)

static int CountFd(const PollFdSet &s, int fd) {
    int n = 0;
    for (const auto &p : s.View()) {
        if (p.fd == fd) {
            ++n;
        }
    }
    return n;
}

static int ActiveCount(const PollFdSet &s) {
    int n = 0;
    for (const auto &p : s.View()) {
        if (p.fd >= 0) {
            ++n;
        }
    }
    return n;
}

// Defect #2: a single fd must never land in more than one poll slot, even when
// several slots are free, and re-adding an existing fd must be a no-op.
static void TestPollFdSet(void) {
    std::printf("TestPollFdSet (defect #2: duplicate/stale fd in poll set)\n");
    PollFdSet s;
    s.Add(3); // e.g. the cancel-pipe read end
    s.Add(5);
    s.Add(6);
    CHECK(ActiveCount(s) == 3);

    // free two slots, then add one fd: it must occupy exactly ONE slot.
    // (the pre-fix AddPoll filled BOTH free slots with the same fd)
    s.Remove(5);
    s.Remove(6);
    CHECK(ActiveCount(s) == 1);
    s.Add(7);
    CHECK(CountFd(s, 7) == 1);
    CHECK(ActiveCount(s) == 2);

    // de-dup: re-adding an existing fd changes nothing
    s.Add(7);
    CHECK(CountFd(s, 7) == 1);
    CHECK(ActiveCount(s) == 2);

    // a recycled fd reuses a free slot and stays unique
    s.Remove(3);
    s.Add(8);
    CHECK(CountFd(s, 8) == 1);
    CHECK(ActiveCount(s) == 2);
}

// Defect #1: draining the pending add/remove queues must clear them so the
// same batch is not replayed on the next poll iteration.
static void TestPendingDevSet(void) {
    std::printf("TestPendingDevSet (defect #1: add/remove event replay)\n");
    PendingDevSet pending;
    // driver switch: old node removed, new node created at the same path
    pending.PushRemove("/dev/input/event5");
    pending.PushAdd("/dev/input/event5");

    std::vector<std::string> removed, added;
    auto onRemove = [&](const std::string &p) { removed.push_back(p); };
    auto onAdd = [&](const std::string &p) { added.push_back(p); };

    pending.Drain(onRemove, onAdd);
    CHECK(removed.size() == 1);
    CHECK(added.size() == 1);
    CHECK(pending.Empty());

    // second drain must do nothing (pre-fix replayed the same batch forever,
    // re-destroying and re-creating the device fd every iteration)
    removed.clear();
    added.clear();
    pending.Drain(onRemove, onAdd);
    CHECK(removed.empty());
    CHECK(added.empty());
    CHECK(pending.Empty());
}

// Defect #3: removing a device must subtract its entire held-key contribution
// so the aggregate "pressed" state converges back to zero.
static void TestBtnPressCounter(void) {
    std::printf("TestBtnPressCounter (defect #3: pressed-state residue -> stuck active)\n");
    using T = BtnPressCounter::Transition;

    BtnPressCounter c;
    const int fdA = 10;
    const int fdB = 11;

    // first key down on A -> aggregate becomes active
    CHECK(c.Press(fdA, true) == T::Pressed);
    // a second key down on A across packets -> still active, no boundary cross
    CHECK(c.Press(fdA, true) == T::None);
    CHECK(c.DeviceCount(fdA) == 2);
    CHECK(c.Total() == 2);

    // B also presses a key -> no boundary cross
    CHECK(c.Press(fdB, true) == T::None);
    CHECK(c.Total() == 3);

    // hot-unplug A while it still holds 2 keys: aggregate drops by exactly 2.
    // (the pre-fix cleanup synthesized a single release, leaving Total()==1.)
    CHECK(c.Erase(fdA) == T::None); // B still holds 1 -> not released yet
    CHECK(c.Total() == 1);
    CHECK(c.DeviceCount(fdA) == 0);

    // B releases its key -> aggregate converges to 0 -> Released published once
    CHECK(c.Press(fdB, false) == T::Released);
    CHECK(c.Total() == 0);

    // a stray release on an idle device must not drive the aggregate negative
    BtnPressCounter c2;
    CHECK(c2.Press(99, false) == T::None);
    CHECK(c2.Total() == 0);

    // removing the device holding the only key reports Released
    BtnPressCounter c3;
    CHECK(c3.Press(7, true) == T::Pressed);
    CHECK(c3.Erase(7) == T::Released);
    CHECK(c3.Total() == 0);

    // removing an unknown device is a harmless no-op
    BtnPressCounter c4;
    CHECK(c4.Erase(123) == T::None);
    CHECK(c4.Total() == 0);
}

int main(void) {
    std::printf("== input_track regression tests ==\n");
    TestPollFdSet();
    TestPendingDevSet();
    TestBtnPressCounter();
    std::printf("\n%d checks, %d failure(s)\n", g_checks, g_failures);
    if (g_failures) {
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    std::printf("RESULT: PASS\n");
    return 0;
}

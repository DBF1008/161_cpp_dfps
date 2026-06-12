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

#include "offscreen_decider.h"

OffscreenDecider::OffscreenDecider() : OffscreenDecider(Params()) {}

OffscreenDecider::OffscreenDecider(const Params &p)
    : p_(p),
      state_(State::ON),
      candidate_(State::ON),
      lastCount_(0),
      lastInputUs_(0),
      pendingSinceUs_(0),
      pending_(false),
      haveCount_(false),
      haveInput_(false) {}

bool OffscreenDecider::Offscreen(void) const { return state_ == State::OFF; }

OffscreenDecider::Decision OffscreenDecider::OnInput(int64_t nowUs) {
    lastInputUs_ = nowUs;
    haveInput_ = true;
    return Evaluate(nowUs);
}

OffscreenDecider::Decision OffscreenDecider::OnTaskCount(int count, int64_t nowUs) {
    lastCount_ = count;
    haveCount_ = true;
    return Evaluate(nowUs);
}

OffscreenDecider::Decision OffscreenDecider::OnTimer(int64_t nowUs) { return Evaluate(nowUs); }

OffscreenDecider::Decision OffscreenDecider::Evaluate(int64_t nowUs) {
    // Recent user input is authoritative: the screen is on.
    bool recentInput = haveInput_ && (nowUs - lastInputUs_) <= p_.inputGuardUs;

    // Map the restricted task count to a raw target through hysteresis. Inside the
    // deadband (exit < count < enter) keep the previous candidate to avoid flapping.
    State raw = candidate_;
    if (haveCount_) {
        if (lastCount_ >= p_.enterTaskNr) {
            raw = State::OFF;
        } else if (lastCount_ <= p_.exitTaskNr) {
            raw = State::ON;
        }
    }
    if (recentInput) {
        raw = State::ON;
    }
    candidate_ = raw;

    Decision d;
    d.offscreen = (state_ == State::OFF);

    // Candidate agrees with the confirmed state: cancel any pending flip.
    if (candidate_ == state_) {
        pending_ = false;
        return d;
    }

    // Candidate disagrees: start/continue the debounce window before committing.
    if (!pending_) {
        pending_ = true;
        pendingSinceUs_ = nowUs;
    }
    int64_t debounceUs = (candidate_ == State::OFF) ? p_.offDebounceUs : p_.onDebounceUs;
    if (nowUs - pendingSinceUs_ >= debounceUs) {
        state_ = candidate_;
        pending_ = false;
        d.offscreen = (state_ == State::OFF);
        d.changed = true;
        return d;
    }

    d.timerPending = true;
    d.timerAtUs = pendingSinceUs_ + debounceUs;
    return d;
}

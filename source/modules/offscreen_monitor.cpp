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

#include "offscreen_monitor.h"
#include "utils/misc.h"
#include <spdlog/spdlog.h>

constexpr char MODULE_NAME[] = "OffscreenMonitor";

OffscreenMonitor::OffscreenMonitor() : dw_(DwCreate(MODULE_NAME)) {}

OffscreenMonitor::~OffscreenMonitor() {}

void OffscreenMonitor::Start(void) {
    using namespace std::placeholders;
    CoSubscribe("cgroup.re.list", std::bind(&OffscreenMonitor::OnRestrictedList, this, _1));
    CoSubscribe("input.touch", std::bind(&OffscreenMonitor::OnInput, this, _1));
    CoSubscribe("input.btn", std::bind(&OffscreenMonitor::OnInput, this, _1));
}

void OffscreenMonitor::OnRestrictedList(const void *data) {
    const auto &pids = CoBridge::Get<PidList>(data);
    Apply(decider_.OnTaskCount(static_cast<int>(pids.size()), GetNowTs()));
}

void OffscreenMonitor::OnInput(const void *) {
    // Any touch/button edge means the user is present and the screen is on.
    Apply(decider_.OnInput(GetNowTs()));
}

void OffscreenMonitor::OnTimer(void) { Apply(decider_.OnTimer(GetNowTs())); }

void OffscreenMonitor::Apply(const OffscreenDecider::Decision &decision) {
    if (decision.changed) {
        bool isOffscreen = decision.offscreen;
        SPDLOG_DEBUG("offscreen.state {}", isOffscreen);
        CoPublish("offscreen.state", &isOffscreen);
    }
    if (decision.timerPending) {
        DwSetWork(
            dw_, [this]() { OnTimer(); }, decision.timerAtUs);
    }
}

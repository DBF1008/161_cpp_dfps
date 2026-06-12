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
#include "offscreen_decider.h"
#include "platform/module_base.h"

// Bridges the CoBridge event bus to the pure OffscreenDecider: it feeds the decider
// the restricted-cpuset task count and user-input edges, arms a DelayedWorker to
// commit debounced flips when no further cgroup event arrives, and publishes
// "offscreen.state" only when the confirmed state changes.
class OffscreenMonitor : public ModuleBase {
public:
    OffscreenMonitor();
    ~OffscreenMonitor();
    void Start(void) override;

private:
    void OnRestrictedList(const void *data);
    void OnInput(const void *data);
    void OnTimer(void);
    void Apply(const OffscreenDecider::Decision &decision);

    OffscreenDecider decider_;
    DelayedWorker::Handle dw_;
};

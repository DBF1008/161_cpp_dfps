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
#include "platform/module_base.h"
#include "topapp_detect.h"
#include "utils/time_counter.h"
#include <mutex>
#include <set>
#include <string>

class TopappMonitor : public ModuleBase {
public:
    TopappMonitor();
    ~TopappMonitor();
    void Start(void) override;

private:
    void OnTopappList(const void *data);
    void DoCheck(bool fromPeriodic);
    void ScheduleNextPoll(void);

    // PID-set based detection (replaces the old count-based topappNr_)
    PidSet confirmedPids_;          // PID set at the last confirmed app switch
    std::string prevPkgName_;       // last published package name

    // Rate-limiting for dumpsys calls
    int64_t lastDumpsysMs_;

    // Periodic safety-net poll
    DelayedWorker::Handle dwPoll_;

    // Debounced check (quick or slow path)
    HeavyWorker::Handle hw_;
    DelayedWorker::Handle dwCheck_;

    // Serialises access from the cpuset-event thread and the periodic-poll
    // thread, both of which may invoke DoCheck() concurrently.
    std::mutex mutex_;
};

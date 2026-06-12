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

#include "topapp_monitor.h"
#include "utils/atrace.h"
#include "utils/misc.h"
#include "utils/misc_android.h"
#include <scn/scn.h>
#include <spdlog/spdlog.h>

constexpr char MODULE_NAME[] = "TopappMonitor";

TopappMonitor::TopappMonitor()
    : lastDumpsysMs_(0),
      dwPoll_(DwCreate(MODULE_NAME)),
      hw_(HwCreate(MODULE_NAME)),
      dwCheck_(DwCreate(MODULE_NAME)) {}

TopappMonitor::~TopappMonitor() {}

void TopappMonitor::Start(void) {
    using namespace std::placeholders;
    CoSubscribe("cgroup.ta.list", std::bind(&TopappMonitor::OnTopappList, this, _1));
    // Kick off the periodic safety-net poll
    ScheduleNextPoll();
}

// ---------------------------------------------------------------------------
// Fast path: triggered by cpuset task-file changes published by CgroupListener
// ---------------------------------------------------------------------------
void TopappMonitor::OnTopappList(const void *data) {
    if (CoHasSubscriber("topapp.pkgName") == false) {
        return;
    }

    const auto &pl = CoBridge::Get<PidList>(data);
    if (pl.empty()) {
        return;
    }

    // --- PID-set based detection (primary signal) ---
    PidSetDiff diff;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        PidSet currentPids = ToPidSet(pl);
        diff = ComparePidSets(currentPids, confirmedPids_);
    }

    if (diff.quickTrigger) {
        // High confidence: PID sets are substantially different -> quick check
        SPDLOG_DEBUG("topapp quick trigger: jaccard={:.2f} countDelta={}", diff.jaccardDistance, diff.countDelta);
        DwSetWork(dwCheck_, [this]() { DoCheck(false); },
                  GetNowTs() + MsToUs(TOPAPP_QUICK_CHECK_DELAY_MS));
        return;
    }

    // --- Count-based fallback (secondary signal) ---
    if (std::abs(diff.countDelta) > TOPAPP_COUNT_DIFF_SLOW) {
        SPDLOG_DEBUG("topapp slow trigger: countDelta={}", diff.countDelta);
        DwSetWork(dwCheck_, [this]() { DoCheck(false); },
                  GetNowTs() + MsToUs(TOPAPP_SLOW_CHECK_DELAY_MS));
    }

    // If neither path fires, the periodic poll will still verify within
    // TOPAPP_PERIODIC_POLL_MS, so missed switches are bounded in time.
}

// ---------------------------------------------------------------------------
// Core check: run dumpsys on the heavy-worker thread, publish if changed
// ---------------------------------------------------------------------------
void TopappMonitor::DoCheck(bool fromPeriodic) {
    // Rate-limit dumpsys invocations
    {
        std::lock_guard<std::mutex> lk(mutex_);
        int64_t nowMs = UsToMs(GetNowTs());
        if (nowMs - lastDumpsysMs_ < TOPAPP_MIN_DUMPSYS_INTERVAL_MS) {
            SPDLOG_DEBUG("topapp check skipped: rate limit (fromPeriodic={})", fromPeriodic);
            return;
        }
        lastDumpsysMs_ = nowMs;
    }

    auto heavywork = [this, fromPeriodic]() {
        ATRACE_SCOPE(GetTopAppName);
        auto pkgName = GetTopAppNameDumpsys();
        if (pkgName.empty()) {
            return;
        }

        std::lock_guard<std::mutex> lk(mutex_);
        if (pkgName != prevPkgName_) {
            SPDLOG_DEBUG("topapp.pkgName {} -> {}", prevPkgName_, pkgName);
            prevPkgName_ = pkgName;
            // Publish the new package name -- DynamicFps will apply the rule
            CoPublish("topapp.pkgName", &pkgName);
            // Update the confirmed PID set so future comparisons use the
            // new app's threads as the baseline.  Re-read the cpuset file
            // because the PIDs at trigger time may already be stale.
            // NOTE: We read inline on the heavy-worker thread which is fine
            // -- the file is tiny (~a few KB).
            // We don't have direct access to the CgroupListener's path here,
            // but we can read the canonical path ourselves.
            std::string buf;
            PidList pl;
            if (ReadFile("/dev/cpuset/top-app/tasks", &buf, 32 * 1024) > 0) {
                scn::scan_list(buf, pl, '\n');
                confirmedPids_ = ToPidSet(pl);
            }
        }
    };
    HwSetWork(hw_, heavywork);
}

// ---------------------------------------------------------------------------
// Periodic safety-net poll
// ---------------------------------------------------------------------------
void TopappMonitor::ScheduleNextPoll(void) {
    auto poll = [this]() {
        if (CoHasSubscriber("topapp.pkgName")) {
            DoCheck(true);
        }
        ScheduleNextPoll(); // reschedule for the next interval
    };
    DwSetWork(dwPoll_, poll, GetNowTs() + MsToUs(TOPAPP_PERIODIC_POLL_MS));
}

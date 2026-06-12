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

#include "supervisor.h"

#include <cerrno>
#include <csignal>
#include <ctime>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

namespace {

void SleepMs(int ms) {
    if (ms <= 0) {
        return;
    }
    struct timespec req = {ms / 1000, static_cast<long>(ms % 1000) * 1000000L};
    struct timespec rem;
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) {
        req = rem;
    }
}

} // namespace

Supervisor::Supervisor(Spawner spawner, int startupGraceMs, int termSig)
    : spawner_(std::move(spawner)), startupGraceMs_(startupGraceMs), termSig_(termSig), currentPid_(0) {}

void Supervisor::SetCrashHandler(CrashHandler handler) { crashHandler_ = std::move(handler); }

pid_t Supervisor::CurrentPid(void) const { return currentPid_; }

pid_t Supervisor::SpawnAndCheck(bool *alive) {
    pid_t pid = spawner_();
    if (pid <= 0) {
        *alive = false;
        return pid;
    }

    // Give the worker time to parse/validate its config and come up. A worker
    // that rejects the config exits during this window.
    SleepMs(startupGraceMs_);

    int status = 0;
    pid_t reaped = waitpid(pid, &status, WNOHANG);
    if (reaped == 0) {
        *alive = true; // still running -> healthy
    } else {
        *alive = false; // exited during startup; reaped here
        if (reaped == pid && WIFSIGNALED(status) && crashHandler_) {
            crashHandler_(pid);
        }
    }
    return pid;
}

void Supervisor::Terminate(pid_t pid) {
    if (pid <= 0) {
        return;
    }
    kill(pid, termSig_); // ESRCH (already gone) is fine, the reap below cleans up
    int status = 0;
    if (waitpid(pid, &status, 0) == pid) {
        if (WIFSIGNALED(status) && crashHandler_) {
            crashHandler_(pid);
        }
    }
}

bool Supervisor::StartInitial(void) {
    bool alive = false;
    pid_t pid = SpawnAndCheck(&alive);
    if (alive) {
        currentPid_ = pid;
        return true;
    }
    return false;
}

bool Supervisor::Reload(void) {
    pid_t serving = currentPid_;
    bool alive = false;
    pid_t pid = SpawnAndCheck(&alive);
    if (alive) {
        // New config is valid: retire the previously serving worker and switch.
        if (serving > 0 && serving != pid) {
            Terminate(serving);
        }
        currentPid_ = pid;
        return true;
    }
    // New config was rejected: the serving worker keeps running untouched.
    return false;
}

void Supervisor::Stop(void) {
    if (currentPid_ > 0) {
        Terminate(currentPid_);
        currentPid_ = 0;
    }
}

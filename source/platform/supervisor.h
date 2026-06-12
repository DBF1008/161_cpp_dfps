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

#include <functional>
#include <sys/types.h>

// Supervises a single long-lived worker process and applies configuration
// reloads without ever dropping a working service.
//
// The core invariant: the currently serving worker is only terminated once a
// replacement worker has been spawned and observed to survive a startup grace
// period. If the replacement dies during startup (for example because the new
// config failed validation), the serving worker is left running untouched, so a
// broken config can never take down dynamic refresh rate. Once a valid config is
// saved, the next reload succeeds and switches over cleanly.
//
// The class is intentionally free of any project/Android dependencies: how a
// worker is spawned and how a crash is reported are both injected, which also
// makes the reload logic unit-testable on a plain host.
class Supervisor {
public:
    // Spawns a worker process. In the parent it must return the child's pid
    // (> 0 on success). In the child it must take over the process and never
    // return (e.g. by running the worker main and exiting).
    using Spawner = std::function<pid_t(void)>;

    // Invoked (in the supervising process, in normal context) when a worker is
    // observed to have died from a signal, i.e. crashed rather than exited.
    using CrashHandler = std::function<void(pid_t)>;

    Supervisor(Spawner spawner, int startupGraceMs, int termSig);

    void SetCrashHandler(CrashHandler handler);

    // Spawns the first worker. Returns true if it survived the startup grace
    // period and is now the serving worker.
    bool StartInitial(void);

    // Spawns a worker with the (potentially new) config.
    //   - If it survives the startup grace period, the previously serving worker
    //     is terminated, the new worker becomes the serving worker, returns true.
    //   - Otherwise the new worker is reaped, the previously serving worker keeps
    //     running, and returns false.
    bool Reload(void);

    // Pid of the worker currently serving, or 0 if none is running.
    pid_t CurrentPid(void) const;

    // Terminates and reaps the serving worker, if any.
    void Stop(void);

private:
    // Spawns a worker and waits out the startup grace period. Sets *alive to
    // whether it is still running afterwards. A worker that died during startup
    // is reaped here, and if it died from a signal the crash handler is invoked.
    pid_t SpawnAndCheck(bool *alive);

    // Sends termSig_ to pid and reaps it. If the reaped worker had already
    // crashed, the crash handler is invoked.
    void Terminate(pid_t pid);

    Spawner spawner_;
    CrashHandler crashHandler_;
    int startupGraceMs_;
    int termSig_;
    pid_t currentPid_;
};

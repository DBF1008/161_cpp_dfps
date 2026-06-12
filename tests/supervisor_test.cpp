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

// Regression test for the config-reload supervision logic.
//
// Reproduces the original bug: when a reloaded config is invalid the daemon used
// to kill the running worker before confirming the replacement, leaving dynamic
// refresh rate dead until the next config change. The fixed Supervisor must keep
// the running worker alive when the new config is rejected, and switch over only
// once a valid config is saved.
//
// The Supervisor is exercised with a fake worker (a forked child whose behavior
// is scripted), so the test needs no Android device, no spdlog, and no NDK.

#include "platform/supervisor.h"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <sys/wait.h>
#include <unistd.h>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (cond) {                                                                                                    \
            printf("  ok   %s\n", #cond);                                                                              \
        } else {                                                                                                       \
            printf("  FAIL %s  (%s:%d)\n", #cond, __FILE__, __LINE__);                                                 \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

constexpr int TERM_SIG = SIGUSR1;
constexpr int GRACE_MS = 200;

// Scripts the next forked worker. Set in the parent before each spawn; the child
// inherits the value through fork() and acts on it.
enum WorkerKind { VALID, INVALID, CRASH };
WorkerKind g_nextKind = VALID;

void ValidWorkerSigHandler(int) { _exit(EXIT_SUCCESS); }

// Spawns a worker child. In the child it never returns to the test harness.
pid_t SpawnFakeWorker(void) {
    pid_t pid = fork();
    if (pid == 0) {
        switch (g_nextKind) {
            case INVALID:
                // Simulate config validation failure: the worker exits at startup.
                _exit(EXIT_FAILURE);
            case CRASH:
                // Simulate a native crash: die from a signal.
                raise(SIGKILL);
                _exit(EXIT_FAILURE); // unreachable
            case VALID:
            default:
                // Healthy worker: stay alive until asked to terminate.
                signal(TERM_SIG, ValidWorkerSigHandler);
                for (;;) {
                    pause();
                }
                _exit(EXIT_SUCCESS); // unreachable
        }
    }
    return pid;
}

// True if pid names a live (non-reaped) process owned by us.
bool ProcAlive(pid_t pid) { return pid > 0 && kill(pid, 0) == 0; }

void ReapStragglers(void) {
    while (waitpid(-1, nullptr, WNOHANG) > 0) {
    }
}

Supervisor MakeSupervisor(void) { return Supervisor(SpawnFakeWorker, GRACE_MS, TERM_SIG); }

// A valid config starts and keeps a worker running.
void TestValidStart(void) {
    printf("[TestValidStart]\n");
    Supervisor sup = MakeSupervisor();
    g_nextKind = VALID;
    CHECK(sup.StartInitial() == true);
    CHECK(sup.CurrentPid() > 0);
    CHECK(ProcAlive(sup.CurrentPid()));
    sup.Stop();
    CHECK(sup.CurrentPid() == 0);
}

// The core regression: an invalid reload must NOT drop the running service, and a
// subsequent valid reload must switch over cleanly.
void TestInvalidReloadKeepsServiceThenRecovers(void) {
    printf("[TestInvalidReloadKeepsServiceThenRecovers]\n");
    Supervisor sup = MakeSupervisor();

    g_nextKind = VALID;
    CHECK(sup.StartInitial() == true);
    pid_t serving = sup.CurrentPid();
    CHECK(ProcAlive(serving));

    // Save a broken config: the replacement worker dies at startup.
    g_nextKind = INVALID;
    CHECK(sup.Reload() == false);
    CHECK(sup.CurrentPid() == serving); // still the original worker
    CHECK(ProcAlive(serving));          // service was NOT interrupted

    // Fix the config and save again: it should switch to a fresh worker.
    g_nextKind = VALID;
    CHECK(sup.Reload() == true);
    pid_t replacement = sup.CurrentPid();
    CHECK(replacement > 0);
    CHECK(replacement != serving);
    CHECK(ProcAlive(replacement));
    CHECK(ProcAlive(serving) == false); // old worker retired

    sup.Stop();
    CHECK(ProcAlive(replacement) == false);
    CHECK(sup.CurrentPid() == 0);
}

// If even the initial config is invalid, the supervisor stays empty and recovers
// once a valid config is provided.
void TestInvalidInitialThenRecover(void) {
    printf("[TestInvalidInitialThenRecover]\n");
    Supervisor sup = MakeSupervisor();

    g_nextKind = INVALID;
    CHECK(sup.StartInitial() == false);
    CHECK(sup.CurrentPid() == 0);

    g_nextKind = VALID;
    CHECK(sup.Reload() == true);
    CHECK(ProcAlive(sup.CurrentPid()));

    sup.Stop();
    CHECK(sup.CurrentPid() == 0);
}

// A worker that crashes (dies from a signal) at startup is reported to the crash
// handler and leaves no serving worker.
void TestCrashInvokesHandler(void) {
    printf("[TestCrashInvokesHandler]\n");
    Supervisor sup = MakeSupervisor();
    int crashCount = 0;
    sup.SetCrashHandler([&crashCount](pid_t) { ++crashCount; });

    g_nextKind = CRASH;
    CHECK(sup.StartInitial() == false);
    CHECK(crashCount == 1);
    CHECK(sup.CurrentPid() == 0);
}

} // namespace

int main(void) {
    TestValidStart();
    TestInvalidReloadKeepsServiceThenRecovers();
    TestInvalidInitialThenRecover();
    TestCrashInvokesHandler();

    ReapStragglers();

    if (g_failures == 0) {
        printf("\nAll supervisor regression checks passed.\n");
        return EXIT_SUCCESS;
    }
    printf("\n%d supervisor regression check(s) FAILED.\n", g_failures);
    return EXIT_FAILURE;
}

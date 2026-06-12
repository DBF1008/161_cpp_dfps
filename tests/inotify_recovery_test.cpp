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

// Regression tests for Inotify watch recovery after a target is deleted, moved
// or replaced. They reproduce the failures described in the bug report:
//   * a daemon-owned config file must keep hot-reloading after an atomic save
//     (the old recovery code could silently drop the re-added watch);
//   * a kernel pseudo file (cpuset / sysfs / device node) must never be
//     fabricated when it disappears, and a failed re-add must not poison the
//     watch table.
//
// The tests use only the public Inotify API and run entirely on a host kernel
// against ordinary temp files, so they need neither root nor Android.

#include "utils/inotify.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <thread>
#include <unistd.h>

namespace {

int g_passed = 0;
int g_failed = 0;

void Check(bool cond, const char *name, const std::string &detail) {
    if (cond) {
        ++g_passed;
        printf("[PASS] %s\n", name);
    } else {
        ++g_failed;
        printf("[FAIL] %s (%s)\n", name, detail.c_str());
    }
}

bool Exists(const std::string &p) { return access(p.c_str(), F_OK) == 0; }

void WriteFile(const std::string &p, const char *data) {
    int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        (void)!write(fd, data, std::strlen(data));
        close(fd);
    }
}

void Append(const std::string &p) {
    int fd = open(p.c_str(), O_WRONLY | O_APPEND);
    if (fd >= 0) {
        (void)!write(fd, "z", 1);
        close(fd);
    }
}

// Replace the target the way most editors save: write a sibling temp file and
// rename it over the original. This unlinks the watched inode (DELETE_SELF /
// IGNORED) while keeping the path itself present.
void AtomicReplace(const std::string &p, const char *data) {
    auto tmp = p + ".tmp";
    WriteFile(tmp, data);
    rename(tmp.c_str(), p.c_str());
}

// Drain inotify events forever on a detached thread. The Inotify object is
// intentionally leaked: the thread blocks in read() for the whole process
// lifetime, so the object must outlive every test; the OS reclaims both on exit.
void SpawnDrainer(Inotify *ino) {
    std::thread([ino]() {
        for (;;) {
            ino->WaitAndHandle();
        }
    }).detach();
}

// Keep modifying the file until the MODIFY counter advances. Recovery happens
// asynchronously on the drainer thread, and writes issued before the watch is
// re-established are simply missed, so we retry within a bounded window.
bool PokeUntil(const std::string &p, std::atomic<int> &counter, int target, int timeoutMs) {
    for (int waited = 0; waited < timeoutMs; waited += 20) {
        Append(p);
        usleep(20 * 1000);
        if (counter.load() >= target) {
            return true;
        }
    }
    return counter.load() >= target;
}

Inotify::Notifier CountModifies(std::atomic<int> &counter) {
    return [&counter](const std::string &, int flag) {
        if (flag & Inotify::MODIFY) {
            ++counter;
        }
    };
}

// A config file (Recovery::Recreate) atomically replaced by an editor must keep
// delivering MODIFY events afterwards. With the old code the re-added watch
// could be erased right after insertion (descriptor reuse), killing hot reload.
void TestRecreateSurvivesReplace(const std::string &dir) {
    auto *ino = new Inotify();
    auto path = dir + "/config_replace";
    WriteFile(path, "v1");
    std::atomic<int> modifies{0};
    ino->Add(path, Inotify::MODIFY, CountModifies(modifies), Inotify::Recovery::Recreate);
    SpawnDrainer(ino);
    usleep(100 * 1000);

    int before = modifies.load();
    AtomicReplace(path, "v2");
    bool ok = PokeUntil(path, modifies, before + 1, 3000);
    Check(ok, "Recreate policy keeps hot-reload alive after atomic replace",
          "no MODIFY delivered on the replaced file, before=" + std::to_string(before) +
              " after=" + std::to_string(modifies.load()));
}

// A pseudo-file watch (Recovery::ReWatch) must likewise recover when its inode
// is swapped out but the path stays present.
void TestRewatchSurvivesReplace(const std::string &dir) {
    auto *ino = new Inotify();
    auto path = dir + "/pseudo_replace";
    WriteFile(path, "v1");
    std::atomic<int> modifies{0};
    ino->Add(path, Inotify::MODIFY, CountModifies(modifies), Inotify::Recovery::ReWatch);
    SpawnDrainer(ino);
    usleep(100 * 1000);

    int before = modifies.load();
    AtomicReplace(path, "v2");
    bool ok = PokeUntil(path, modifies, before + 1, 3000);
    Check(ok, "ReWatch policy re-attaches after atomic replace",
          "no MODIFY delivered on the replaced file, before=" + std::to_string(before) +
              " after=" + std::to_string(modifies.load()));
}

// The core bug: a deleted ReWatch target (a kernel pseudo file) must NOT be
// recreated as a bogus regular file. The old code unconditionally creat()'d it.
void TestRewatchDoesNotRecreate(const std::string &dir) {
    auto *ino = new Inotify();
    auto path = dir + "/pseudo_delete";
    WriteFile(path, "v1");
    ino->Add(path, Inotify::MODIFY, [](const std::string &, int) {}, Inotify::Recovery::ReWatch);
    SpawnDrainer(ino);
    usleep(100 * 1000);

    unlink(path.c_str());
    // Recovery does a ~500ms settle before re-adding; give it room to run.
    usleep(1500 * 1000);
    Check(!Exists(path), "ReWatch policy does not recreate a deleted pseudo file",
          "the watched path was fabricated after deletion");
}

// A deleted Recovery::Recreate target (the daemon's own config) should be
// recreated and the watch re-established, so this behavior is preserved.
void TestRecreateRebornAfterDelete(const std::string &dir) {
    auto *ino = new Inotify();
    auto path = dir + "/config_delete";
    WriteFile(path, "v1");
    std::atomic<int> modifies{0};
    ino->Add(path, Inotify::MODIFY, CountModifies(modifies), Inotify::Recovery::Recreate);
    SpawnDrainer(ino);
    usleep(100 * 1000);

    unlink(path.c_str());
    usleep(1500 * 1000); // settle + recreate + re-add
    bool reborn = Exists(path);
    Check(reborn, "Recreate policy recreates a deleted owned file",
          "the config file was not recreated after deletion");

    int before = modifies.load();
    bool live = PokeUntil(path, modifies, before + 1, 3000);
    Check(live, "Recreate policy re-watches the recreated file",
          "no MODIFY delivered after the file was recreated");
}

} // namespace

int main() {
    char tmpl[] = "/tmp/dfps_inotify_test_XXXXXX";
    const char *dir = mkdtemp(tmpl);
    if (dir == nullptr) {
        printf("could not create temp dir\n");
        return 2;
    }

    TestRecreateSurvivesReplace(dir);
    TestRewatchSurvivesReplace(dir);
    TestRewatchDoesNotRecreate(dir);
    TestRecreateRebornAfterDelete(dir);

    printf("\n%d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}

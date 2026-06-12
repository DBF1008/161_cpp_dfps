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

#include "inotify.h"
#include "atrace.h"
#include "fmt_exception.h"
#include <fcntl.h>
#include <spdlog/spdlog.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>

constexpr int WAIT_MOVE_US = 500 * 1000;
constexpr int RECREATE_DEFAULT_PERM = 0666;
constexpr std::size_t EVT_BUF_SIZE = 65536;

Inotify::Inotify() : buf_(EVT_BUF_SIZE) {
    fd_ = inotify_init();
    if (fd_ < 0) {
        throw FmtException("Cannot make inotify handle");
    }
}

Inotify::~Inotify() {
    for (const auto &[wd, item] : items_) {
        inotify_rm_watch(fd_, wd);
    }
    close(fd_);
}

void Inotify::Add(const std::string &path, int mask, Notifier notifier, Recovery recovery) {
    mask |= DELETE_SELF | MOVE_SELF;
    auto wd = inotify_add_watch(fd_, path.c_str(), mask);
    if (wd < 0) {
        throw FmtException("Cannot watch file '{}'", path);
    }

    WatchItem item;
    item.path = path;
    item.mask = mask;
    item.notifier = notifier;
    item.recovery = recovery;
    items_[wd] = item;
}

void Inotify::WaitAndHandle(void) {
    auto len = read(fd_, buf_.data(), buf_.size());
    ATRACE_SCOPE(InotifyHandle);
    ssize_t off = 0;
    while (off < len) {
        auto evt = reinterpret_cast<struct inotify_event *>(buf_.data() + off);
        off += sizeof(struct inotify_event) + evt->len;
        auto it = items_.find(evt->wd);
        if (it == items_.end()) {
            continue;
        }
        const auto &item = it->second;
        // AtraceScopeHelper ____ash(item.path);
        if (item.notifier && (evt->mask & item.mask)) {
            item.notifier(evt->len ? evt->name : item.path, evt->mask);
        }
        // The kernel auto-removed this watch (target deleted, moved or replaced,
        // or the event queue overflowed). Re-establish it. NOTE: Rewatch()
        // mutates items_, so `it` and `item` must not be used afterwards.
        if (evt->mask & (IGNORED | DELETE_SELF | MOVE_SELF)) {
            Rewatch(evt->wd);
        }
    }
}

void Inotify::Rewatch(int oldWd) {
    auto it = items_.find(oldWd);
    if (it == items_.end()) {
        return;
    }
    // Copy the watch info, then drop the stale descriptor *before* re-adding.
    // The kernel may immediately hand the same wd number back for the new watch;
    // erasing after the insert would then delete the entry we just created and
    // silently kill the watch (e.g. config hot-reload would stop working).
    WatchItem item = it->second;
    items_.erase(it);

    if (access(item.path.c_str(), F_OK) != 0) {
        // Give a moved/replaced/briefly-missing target a moment to settle.
        usleep(WAIT_MOVE_US);
        if (access(item.path.c_str(), F_OK) != 0 && item.recovery == Recovery::Recreate) {
            // Only regular files this daemon owns may be recreated. System
            // pseudo files (cpuset, sysfs, device nodes) must never be
            // fabricated, otherwise we shadow the real kernel interface.
            int fd = creat(item.path.c_str(), RECREATE_DEFAULT_PERM);
            if (fd >= 0) {
                close(fd);
            }
        }
    }

    auto wd = inotify_add_watch(fd_, item.path.c_str(), item.mask);
    if (wd < 0) {
        // Target is gone for good (e.g. a cpuset this device does not have).
        // Drop the watch cleanly instead of spinning or poisoning items_ with a
        // bogus -1 entry that would make every later event unreliable.
        SPDLOG_WARN("Lost inotify watch on '{}', stopped monitoring it", item.path);
        return;
    }
    items_[wd] = item;
}

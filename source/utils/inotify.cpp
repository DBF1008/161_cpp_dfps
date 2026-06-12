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
#include <algorithm>
#include <fcntl.h>
#include <spdlog/spdlog.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>

constexpr int WAIT_MOVE_US = 500 * 1000;
constexpr int RECREATE_PERM = 0666;
constexpr std::size_t EVT_BUF_SIZE = 65536;
constexpr int MAX_RETRY_COUNT = 10;
constexpr int64_t BASE_RETRY_INTERVAL_US = 1000 * 1000;       // 1 second
constexpr int64_t MAX_RETRY_INTERVAL_US = 60LL * 1000 * 1000; // 60 seconds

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

void Inotify::Add(const std::string &path, int mask, Notifier notifier, bool allowCreate) {
    mask |= DELETE_SELF | MOVE_SELF;
    auto wd = inotify_add_watch(fd_, path.c_str(), mask);
    if (wd < 0) {
        throw FmtException("Cannot watch file '{}'", path);
    }

    WatchItem item;
    item.path = path;
    item.mask = mask;
    item.notifier = notifier;
    item.allowCreate = allowCreate;
    item.retryCount = 0;
    item.retryTime = 0;
    item.generation = 0;
    items_[wd] = item;
}

void Inotify::WaitAndHandle(void) {
    auto len = read(fd_, buf_.data(), buf_.size());
    ATRACE_SCOPE(InotifyHandle);

    // Collect re-watch requests to process after the event batch,
    // preventing watch-descriptor reuse races within the same batch.
    struct ReWatchInfo {
        int oldWd;
        std::string path;
        int mask;
        Notifier notifier;
        bool allowCreate;
        int retryCount;
    };
    std::vector<ReWatchInfo> rewatchList;

    ssize_t off = 0;
    while (off < len) {
        auto evt = reinterpret_cast<struct inotify_event *>(buf_.data() + off);
        off += sizeof(struct inotify_event) + evt->len;
        auto it = items_.find(evt->wd);
        if (it == items_.end()) {
            continue;
        }
        const auto &item = it->second;

        // Skip stale IGNORED events from a previous watch that happened to
        // share the same watch descriptor (guarded by generation counter).
        if ((evt->mask & IGNORED) && item.generation != 0) {
            // This is a stale IGNORED for an old watch — skip silently
            continue;
        }

        if (item.notifier && (evt->mask & item.mask)) {
            item.notifier(evt->len ? evt->name : item.path, evt->mask);
        }

        // Collect re-watch info for deferred processing
        if (evt->mask & (DELETE_SELF | MOVE_SELF)) {
            ReWatchInfo rw;
            rw.oldWd = evt->wd;
            rw.path = item.path;
            rw.mask = item.mask;
            rw.notifier = item.notifier;
            rw.allowCreate = item.allowCreate;
            rw.retryCount = item.retryCount;
            rewatchList.push_back(std::move(rw));
            items_.erase(evt->wd);
        }

        // Clean up on IGNORED (generation 0 means this is a genuine IGNORED
        // for the current watch, e.g. from external inotify_rm_watch).
        if (evt->mask & IGNORED) {
            items_.erase(evt->wd);
        }
    }

    // Deferred re-watch: processed after all events to avoid wd reuse races
    for (auto &rw : rewatchList) {
        // Explicitly drop the old watch descriptor in case the kernel hasn't
        // fully released it yet (belt-and-suspenders).
        inotify_rm_watch(fd_, rw.oldWd);

        const char *path = rw.path.c_str();

        // Wait briefly for the file to reappear at the original path
        if (access(path, F_OK) != 0) {
            usleep(WAIT_MOVE_US);
        }

        // If the file is still missing after the grace period, decide whether
        // to create it (only for regular files, never for system pseudo-files
        // like cpuset/tasks which are managed by the kernel).
        if (access(path, F_OK) != 0) {
            if (rw.allowCreate) {
                int fd = creat(path, RECREATE_PERM);
                if (fd >= 0) {
                    close(fd);
                }
            } else {
                // System pseudo-file: back off and retry later
                rw.retryCount++;
                if (rw.retryCount >= MAX_RETRY_COUNT) {
                    SPDLOG_WARN("Giving up re-watch of '{}' after {} retries", rw.path, rw.retryCount);
                    continue;
                }
                int64_t backoff = std::min(BASE_RETRY_INTERVAL_US * (1LL << std::min(rw.retryCount - 1, 6)),
                                           MAX_RETRY_INTERVAL_US);
                SPDLOG_WARN("System path '{}' not available, retry #{} in {}ms", rw.path, rw.retryCount,
                            backoff / 1000);
                usleep(static_cast<useconds_t>(backoff));
                if (access(path, F_OK) != 0) {
                    continue; // still missing, skip re-watch for now
                }
            }
        }

        // File is available (or was just created), re-establish the watch
        auto wd = inotify_add_watch(fd_, path, rw.mask);
        if (wd < 0) {
            SPDLOG_WARN("Failed to re-watch '{}': {}", rw.path, strerror(errno));
            continue;
        }

        WatchItem newItem;
        newItem.path = rw.path;
        newItem.mask = rw.mask;
        newItem.notifier = rw.notifier;
        newItem.allowCreate = rw.allowCreate;
        newItem.retryCount = 0; // reset on success
        newItem.retryTime = 0;
        newItem.generation = ++nextGeneration_;
        items_[wd] = newItem;
    }
}

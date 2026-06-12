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

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <sys/poll.h>
#include <vector>

// Pure, dependency-free helpers for the input-device tracking / poll-refresh
// chain used by InputListener. Kept free of cobridge/spdlog/threads so the
// logic can be unit-tested on the host.

// Queues input-device add/remove paths reported by inotify, to be applied
// ("drained") later by the polling thread. Drain() clears both queues so the
// same batch of events can never be replayed on subsequent poll iterations.
class PendingDevSet {
public:
    void PushAdd(const std::string &path) { add_.push_back(path); }
    void PushRemove(const std::string &path) { remove_.push_back(path); }

    // Apply removes first, then adds, then clear both queues.
    template <typename RemoveFn, typename AddFn>
    void Drain(const RemoveFn &removeFn, const AddFn &addFn) {
        for (const auto &p : remove_) {
            removeFn(p);
        }
        for (const auto &p : add_) {
            addFn(p);
        }
        remove_.clear();
        add_.clear();
    }

    bool Empty(void) const { return add_.empty() && remove_.empty(); }
    std::size_t AddCount(void) const { return add_.size(); }
    std::size_t RemoveCount(void) const { return remove_.size(); }

private:
    std::vector<std::string> add_;
    std::vector<std::string> remove_;
};

// Manages the pollfd array passed to poll(). A freed slot is marked with
// fd = -1 (poll() ignores negative fds). Add() de-duplicates and reuses the
// first free slot only, so a single fd can never be inserted into multiple
// slots (which would make poll() report and process the same/stale fd more
// than once).
class PollFdSet {
public:
    void Add(int fd) {
        // already tracked: nothing to do (avoid duplicate entries)
        for (const auto &p : fds_) {
            if (p.fd == fd) {
                return;
            }
        }
        pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLIN;
        // reuse the first free slot, then stop
        for (auto &p : fds_) {
            if (p.fd < 0) {
                p = pfd;
                return;
            }
        }
        fds_.push_back(pfd);
    }

    void Remove(int fd) {
        for (auto &p : fds_) {
            if (p.fd == fd) {
                p.fd = -1;
                return;
            }
        }
    }

    pollfd *Data(void) { return fds_.data(); }
    std::size_t Size(void) const { return fds_.size(); }
    const std::vector<pollfd> &View(void) const { return fds_; }

private:
    std::vector<pollfd> fds_;
};

// Aggregates "is any button/key currently pressed" across all btn/mouse
// devices. Each device's contribution is counted separately so that removing
// a device subtracts exactly that device's held-key count, letting the
// aggregate converge back to zero even when the device is unplugged while
// keys are held.
class BtnPressCounter {
public:
    enum class Transition { None, Pressed, Released };

    // Apply one key event for the given device fd. Returns the aggregate
    // transition across the zero boundary (0 <-> positive), else None.
    Transition Press(int fd, bool down) {
        auto &devCnt = counts_[fd];
        if (!down && devCnt <= 0) {
            // stray release for a device with nothing held: ignore so it
            // cannot pull the aggregate below this device's real contribution
            return Transition::None;
        }
        int before = total_;
        devCnt += down ? 1 : -1;
        total_ = std::max(0, total_ + (down ? 1 : -1));
        return Cross(before, total_);
    }

    // Remove a device, subtracting its entire held contribution at once.
    Transition Erase(int fd) {
        auto it = counts_.find(fd);
        if (it == counts_.end()) {
            return Transition::None;
        }
        int devCnt = it->second;
        counts_.erase(it);
        if (devCnt <= 0) {
            return Transition::None;
        }
        int before = total_;
        total_ = std::max(0, total_ - devCnt);
        return Cross(before, total_);
    }

    int Total(void) const { return total_; }
    int DeviceCount(int fd) const {
        auto it = counts_.find(fd);
        return it == counts_.end() ? 0 : it->second;
    }

private:
    static Transition Cross(int before, int after) {
        if (before == 0 && after > 0) {
            return Transition::Pressed;
        }
        if (before > 0 && after == 0) {
            return Transition::Released;
        }
        return Transition::None;
    }

    std::map<int, int> counts_;
    int total_ = 0;
};

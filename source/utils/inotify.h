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

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

class Inotify {
public:
    using Notifier = std::function<void(const std::string &, int)>;

    // How to recover a watch whose target was deleted, moved or replaced.
    //   ReWatch  - only re-attach to the path if it (still) exists. Never create
    //              it. Use for kernel pseudo files (cpuset, sysfs, /dev nodes)
    //              that must not be fabricated.
    //   Recreate - re-attach to the path, creating an empty file first if it is
    //              truly gone. Use only for regular files this daemon owns
    //              (e.g. its own config file).
    enum class Recovery { ReWatch, Recreate };

    enum {
        ACCESS = 0x00000001,
        MODIFY = 0x00000002,
        ATTRIB = 0x00000004,
        CLOSE_WRITE = 0x00000008,
        CLOSE_NOWRITE = 0x00000010,
        OPEN = 0x00000020,
        MOVED_FROM = 0x00000040,
        MOVED_TO = 0x00000080,
        CREATE = 0x00000100,
        DELETE = 0x00000200,
        DELETE_SELF = 0x00000400,
        MOVE_SELF = 0x00000800,
        UNMOUNT = 0x00002000,
        Q_OVERFLOW = 0x00004000,
        IGNORED = 0x00008000,
        CLOSE = (CLOSE_WRITE | CLOSE_NOWRITE),
        MOVE = (MOVED_FROM | MOVED_TO),
        ONLYDIR = 0x01000000,
        DONT_FOLLOW = 0x02000000,
        EXCL_UNLINK = 0x04000000,
        MASK_CREATE = 0x10000000,
        MASK_ADD = 0x20000000,
        ISDIR = 0x40000000,
        ONESHOT = 0x80000000
    };

    Inotify();
    ~Inotify();

    void Add(const std::string &path, int mask, Notifier notifier, Recovery recovery = Recovery::ReWatch);
    void WaitAndHandle(void);

private:
    struct WatchItem {
        Notifier notifier;
        std::string path;
        int mask;
        Recovery recovery;
    };

    // Re-establish the watch identified by oldWd after its target was deleted,
    // moved or replaced. Safe against descriptor reuse and add failures.
    void Rewatch(int oldWd);

    int fd_;
    std::unordered_map<int, WatchItem> items_;
    std::vector<uint8_t> buf_;
};

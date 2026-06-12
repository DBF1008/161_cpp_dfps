#!/usr/bin/env bash
#
# Copyright (C) 2021-2022 Matt Yang
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

# Builds and runs the config-reload supervision regression test on the host.
# Self-contained: needs only a C++17 host compiler (no Android NDK / device).

set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
CXX="${CXX:-c++}"
BUILD="$HERE/build"
BIN="$BUILD/supervisor_test"

mkdir -p "$BUILD"

echo ">>> Compiling supervisor regression test with $CXX"
"$CXX" -std=c++17 -O0 -g -Wall -Wextra \
    -I "$ROOT/source" \
    "$ROOT/source/platform/supervisor.cpp" \
    "$HERE/supervisor_test.cpp" \
    -o "$BIN"

echo ">>> Running supervisor regression test"
"$BIN"

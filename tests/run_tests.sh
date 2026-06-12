#!/bin/bash
# Build and run OffscreenDetector regression tests
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

echo "=== Building OffscreenDetector regression tests ==="
g++ -std=c++17 -Wall -Wextra -O0 -g \
    -I"$PROJECT_DIR/source" \
    -o "$SCRIPT_DIR/test_offscreen_detector" \
    "$SCRIPT_DIR/test_offscreen_detector.cpp"

echo "=== Running tests ==="
"$SCRIPT_DIR/test_offscreen_detector"
exit_code=$?

# Cleanup
rm -f "$SCRIPT_DIR/test_offscreen_detector"

exit $exit_code

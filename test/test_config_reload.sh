#!/bin/bash
# test_config_reload.sh - Regression tests for dfps config hot-reload fix
#
# Tests that:
#   1. Valid configs pass `dfps --check` (exit 0)
#   2. Invalid configs fail `dfps --check` (exit 1) with correct error messages
#   3. Invalid configs do not disrupt the running worker (daemon integration test)
#
# Usage:
#   ./test_config_reload.sh [path_to_dfps_binary]
#
# The binary can be either a host build or pushed from an Android device build.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
CONFIGS_DIR="${SCRIPT_DIR}/configs"

# --- Locate dfps binary ---
if [ $# -ge 1 ]; then
    DFPS="$1"
elif [ -x "${SCRIPT_DIR}/../build/runnable/dfps" ]; then
    DFPS="${SCRIPT_DIR}/../build/runnable/dfps"
elif command -v dfps >/dev/null 2>&1; then
    DFPS="$(command -v dfps)"
else
    echo "SKIP: dfps binary not found. Pass its path as the first argument."
    echo "      Build with: cmake -B build -DCMAKE_BUILD_TYPE=Debug && cmake --build build"
    exit 0
fi

if [ ! -x "$DFPS" ]; then
    echo "FAIL: dfps binary '$DFPS' is not executable"
    exit 1
fi

echo "Using dfps binary: $DFPS"
echo ""

PASS=0
FAIL=0
TOTAL=0

# --- Helper functions ---

# assert_check_pass <config_file> <test_name>
assert_check_pass() {
    local config="$1"
    local name="$2"
    TOTAL=$((TOTAL + 1))

    local output
    output=$("$DFPS" --check "$config" 2>&1)
    local rc=$?

    if [ $rc -eq 0 ]; then
        echo "PASS: $name"
        PASS=$((PASS + 1))
    else
        echo "FAIL: $name (expected exit 0, got $rc)"
        echo "      output: $output"
        FAIL=$((FAIL + 1))
    fi
}

# assert_check_fail <config_file> <test_name> <expected_error_substring>
assert_check_fail() {
    local config="$1"
    local name="$2"
    local expected_msg="$3"
    TOTAL=$((TOTAL + 1))

    local output
    output=$("$DFPS" --check "$config" 2>&1)
    local rc=$?

    if [ $rc -ne 0 ]; then
        if echo "$output" | grep -q "$expected_msg"; then
            echo "PASS: $name"
            PASS=$((PASS + 1))
        else
            echo "FAIL: $name (exit $rc, but expected error message containing '$expected_msg')"
            echo "      actual output: $output"
            FAIL=$((FAIL + 1))
        fi
    else
        echo "FAIL: $name (expected non-zero exit, got 0)"
        echo "      output: $output"
        FAIL=$((FAIL + 1))
    fi
}

# --- Part 1: Valid configs should pass validation ---

echo "=== Part 1: Valid configs ==="

assert_check_pass "${CONFIGS_DIR}/valid_default.txt" \
    "valid_default: standard config passes validation"

assert_check_pass "${CONFIGS_DIR}/valid_sf_backdoor.txt" \
    "valid_sf_backdoor: SF backdoor config passes validation"

assert_check_pass "${CONFIGS_DIR}/valid_minimal.txt" \
    "valid_minimal: minimal config passes validation"

assert_check_pass "${CONFIGS_DIR}/valid_with_comments.txt" \
    "valid_with_comments: config with comments passes validation"

echo ""

# --- Part 2: Invalid configs should fail validation ---

echo "=== Part 2: Invalid configs ==="

assert_check_fail "${CONFIGS_DIR}/invalid_missing_offscreen.txt" \
    "invalid_missing_offscreen: missing offscreen rule detected" \
    "Offscreen rule not specified"

assert_check_fail "${CONFIGS_DIR}/invalid_missing_default.txt" \
    "invalid_missing_default: missing default rule detected" \
    "Default rule not specified"

assert_check_fail "${CONFIGS_DIR}/invalid_backdoor_mismatch.txt" \
    "invalid_backdoor_mismatch: Hz rules with backdoor=0 detected" \
    "is invalid"

assert_check_fail "${CONFIGS_DIR}/invalid_hz_with_backdoor.txt" \
    "invalid_hz_with_backdoor: backdoor rules with backdoor=1 detected" \
    "is invalid"

assert_check_fail "${CONFIGS_DIR}/invalid_bad_tunable.txt" \
    "invalid_bad_tunable: non-numeric tunable value detected" \
    "Invalid value"

echo ""

# --- Part 3: Non-existent config ---

echo "=== Part 3: Edge cases ==="

TOTAL=$((TOTAL + 1))
output=$("$DFPS" --check "/nonexistent/config.txt" 2>&1)
rc=$?
if [ $rc -ne 0 ]; then
    echo "PASS: nonexistent_config: non-existent file rejected"
    PASS=$((PASS + 1))
else
    echo "FAIL: nonexistent_config: expected non-zero exit for non-existent file"
    FAIL=$((FAIL + 1))
fi

echo ""

# --- Part 4: Daemon integration test ---
# Verify that invalid config does not kill the running worker.
# This test starts the daemon, writes a bad config, and checks that the
# worker process is still alive afterwards.

echo "=== Part 4: Daemon integration (config reload resilience) ==="

TMPDIR_TEST=$(mktemp -d)
INTEGRATION_CONFIG="${TMPDIR_TEST}/dfps_integration.txt"
LOG_FILE="${TMPDIR_TEST}/dfps.log"

# Write a valid initial config
cat > "$INTEGRATION_CONFIG" <<'CONF'
/touchSlackMs 4000
/useSfBackdoor 0
- -1 -1
* 60 120
CONF

# Start daemon in background
"$DFPS" -o "$LOG_FILE" "$INTEGRATION_CONFIG" &
DAEMON_PARENT_PID=$!

# Give it time to start (daemon fork + worker startup)
sleep 2

# Find the daemon process (child of DAEMON_PARENT_PID)
# The daemon is the first fork child
DAEMON_PID=$(pgrep -P "$DAEMON_PARENT_PID" 2>/dev/null | head -1)

if [ -z "$DAEMON_PID" ]; then
    # On some systems the parent already exited; try finding by process name
    DAEMON_PID=$(pgrep -f "dfps.*${INTEGRATION_CONFIG}" 2>/dev/null | head -1)
fi

if [ -n "$DAEMON_PID" ]; then
    # Find the worker process (child of the daemon)
    WORKER_PID=$(pgrep -P "$DAEMON_PID" 2>/dev/null | head -1)

    if [ -n "$WORKER_PID" ]; then
        TOTAL=$((TOTAL + 1))

        # Write an INVALID config (missing offscreen rule)
        cat > "$INTEGRATION_CONFIG" <<'CONF'
/useSfBackdoor 0
* 60 120
CONF

        # Trigger inotify by closing the file (already done by cat >)
        # Wait for the daemon to notice and process
        sleep 2

        # Check if the worker is still alive
        if kill -0 "$WORKER_PID" 2>/dev/null; then
            echo "PASS: daemon_keeps_worker: worker survived invalid config reload"
            PASS=$((PASS + 1))
        else
            echo "FAIL: daemon_keeps_worker: worker was killed after invalid config"
            FAIL=$((FAIL + 1))
        fi

        TOTAL=$((TOTAL + 1))
        # Check log for the expected message
        if grep -q "Invalid config, keeping current" "$LOG_FILE" 2>/dev/null; then
            echo "PASS: daemon_logs_rejection: daemon logged config rejection"
            PASS=$((PASS + 1))
        else
            echo "FAIL: daemon_logs_rejection: expected 'Invalid config' in log"
            echo "      log contents:"
            cat "$LOG_FILE" 2>/dev/null | head -20
            FAIL=$((FAIL + 1))
        fi

        # Now fix the config and verify the worker restarts
        TOTAL=$((TOTAL + 1))
        OLD_WORKER_PID="$WORKER_PID"

        cat > "$INTEGRATION_CONFIG" <<'CONF'
/useSfBackdoor 0
- -1 -1
* 60 120
CONF
        sleep 3

        NEW_WORKER_PID=$(pgrep -P "$DAEMON_PID" 2>/dev/null | head -1)
        if [ -n "$NEW_WORKER_PID" ] && [ "$NEW_WORKER_PID" != "$OLD_WORKER_PID" ]; then
            echo "PASS: daemon_restart_after_fix: new worker started after config fix"
            PASS=$((PASS + 1))
        else
            echo "FAIL: daemon_restart_after_fix: expected new worker (old=$OLD_WORKER_PID, new=$NEW_WORKER_PID)"
            FAIL=$((FAIL + 1))
        fi
    else
        echo "SKIP: Could not find worker process (daemon PID=$DAEMON_PID)"
    fi
else
    echo "SKIP: Could not find daemon process for integration test"
    echo "      (This test may require root or specific permissions)"
fi

# Cleanup: kill the daemon and its children
kill "$DAEMON_PARENT_PID" 2>/dev/null
wait "$DAEMON_PARENT_PID" 2>/dev/null
sleep 1
# Kill any remaining dfps processes from this test
pkill -f "dfps.*${INTEGRATION_CONFIG}" 2>/dev/null
rm -rf "$TMPDIR_TEST"

echo ""

# --- Summary ---

echo "================================"
echo "Results: $PASS/$TOTAL passed, $FAIL failed"
echo "================================"

if [ $FAIL -gt 0 ]; then
    exit 1
fi
exit 0

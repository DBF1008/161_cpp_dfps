/*
 * Regression tests for OffscreenDetector state machine.
 *
 * Build & run:
 *   g++ -std=c++17 -I../source -o test_offscreen_detector test_offscreen_detector.cpp && ./test_offscreen_detector
 */

#include "modules/offscreen_detector.h"
#include <cassert>
#include <cstdio>

static int passed;
static int failed;

#define CHECK(cond, msg)                                                                                               \
    do {                                                                                                               \
        if (cond) {                                                                                                    \
            passed++;                                                                                                  \
        } else {                                                                                                       \
            failed++;                                                                                                  \
            printf("  FAIL: %s  (%s:%d)\n", msg, __FILE__, __LINE__);                                                  \
        }                                                                                                              \
    } while (0)

// ---------------------------------------------------------------------------
// 1. Normal offscreen entry: sustained high restricted count
// ---------------------------------------------------------------------------
static void test_normal_offscreen_entry() {
    printf("[test] normal offscreen entry\n");
    OffscreenDetector d;
    bool changed;

    // First two samples above ENTER_THR – not enough
    changed = d.Update(25);
    CHECK(!changed && !d.isOffscreen, "sample 1: still on-screen");
    changed = d.Update(25);
    CHECK(!changed && !d.isOffscreen, "sample 2: still on-screen");

    // Third consecutive sample – should flip
    changed = d.Update(25);
    CHECK(changed && d.isOffscreen, "sample 3: entered offscreen");
}

// ---------------------------------------------------------------------------
// 2. Normal offscreen recovery: sustained low restricted count
// ---------------------------------------------------------------------------
static void test_normal_offscreen_recovery() {
    printf("[test] normal offscreen recovery\n");
    OffscreenDetector d;

    // Force offscreen state
    d.Update(30);
    d.Update(30);
    d.Update(30);
    assert(d.isOffscreen);

    bool changed;
    // Two samples below EXIT_THR – not enough
    changed = d.Update(3);
    CHECK(!changed && d.isOffscreen, "recovery sample 1: still offscreen");
    changed = d.Update(3);
    CHECK(!changed && d.isOffscreen, "recovery sample 2: still offscreen");

    // Third sample – should recover
    changed = d.Update(3);
    CHECK(changed && !d.isOffscreen, "recovery sample 3: back on-screen");
}

// ---------------------------------------------------------------------------
// 3. Transient spike does NOT trigger offscreen (lock-screen animation)
// ---------------------------------------------------------------------------
static void test_transient_spike_rejected() {
    printf("[test] transient spike rejected\n");
    OffscreenDetector d;
    bool changed;

    // Normal count
    d.Update(5);
    CHECK(!d.isOffscreen, "baseline: on-screen");

    // One-spike to 30 (lock animation pushes tasks to restricted)
    changed = d.Update(30);
    CHECK(!changed && !d.isOffscreen, "spike 1: still on-screen (stableCount=1)");

    // Count drops back before STABLE_CNT is reached
    changed = d.Update(8);
    CHECK(!changed && !d.isOffscreen, "drop: counter should reset");

    // Another spike
    changed = d.Update(30);
    CHECK(!changed && !d.isOffscreen, "spike 2: still on-screen (stableCount=1 again)");

    // And drops again
    changed = d.Update(5);
    CHECK(!changed && !d.isOffscreen, "drop 2: still on-screen");
}

// ---------------------------------------------------------------------------
// 4. Spike of exactly STABLE_CNT-1 samples does NOT flip
// ---------------------------------------------------------------------------
static void test_short_spike_rejected() {
    printf("[test] short spike (STABLE_CNT-1) rejected\n");
    OffscreenDetector d;

    d.Update(25); // stableCount=1
    d.Update(25); // stableCount=2
    bool changed = d.Update(5); // resets counter
    CHECK(!changed && !d.isOffscreen, "short spike reset: still on-screen");
}

// ---------------------------------------------------------------------------
// 5. Hysteresis: count between EXIT_THR and ENTER_THR preserves state
// ---------------------------------------------------------------------------
static void test_hysteresis_dead_zone() {
    printf("[test] hysteresis dead zone\n");
    OffscreenDetector d;
    bool changed;

    // Start on-screen, count in dead zone (between EXIT_THR=8 and ENTER_THR=20)
    changed = d.Update(12);
    CHECK(!changed && !d.isOffscreen, "dead zone while on-screen: no change");

    // Force offscreen
    d.Update(30);
    d.Update(30);
    d.Update(30);
    assert(d.isOffscreen);

    // Count in dead zone – should stay offscreen
    changed = d.Update(12);
    CHECK(!changed && d.isOffscreen, "dead zone while offscreen: no change");
    changed = d.Update(15);
    CHECK(!changed && d.isOffscreen, "dead zone while offscreen: no change (2)");
}

// ---------------------------------------------------------------------------
// 6. Top-app veto prevents false offscreen
// ---------------------------------------------------------------------------
static void test_topapp_veto_blocks_offscreen() {
    printf("[test] top-app veto blocks offscreen\n");
    OffscreenDetector d;

    // Feed a valid top-app count with active tasks
    d.topappNr = 10;
    d.topappValid = true;

    bool changed;
    // Even sustained high restricted count should not flip
    changed = d.Update(30);
    CHECK(!changed && !d.isOffscreen, "veto 1: blocked");
    changed = d.Update(30);
    CHECK(!changed && !d.isOffscreen, "veto 2: blocked");
    changed = d.Update(30);
    CHECK(!changed && !d.isOffscreen, "veto 3: blocked");
    changed = d.Update(30);
    CHECK(!changed && !d.isOffscreen, "veto 4: still blocked");
}

// ---------------------------------------------------------------------------
// 7. Top-app veto clears when top-app drops – offscreen can proceed
// ---------------------------------------------------------------------------
static void test_topapp_veto_clears() {
    printf("[test] top-app veto clears when top-app drops\n");
    OffscreenDetector d;
    d.topappNr = 10;
    d.topappValid = true;

    // Veto active
    d.Update(30);
    d.Update(30);
    CHECK(!d.isOffscreen, "veto active: on-screen");

    // Top-app drops (screen really turns off)
    d.topappNr = 0;

    bool changed;
    changed = d.Update(30);
    CHECK(!changed, "after veto clear, sample 1: not yet");
    changed = d.Update(30);
    CHECK(!changed, "after veto clear, sample 2: not yet");
    changed = d.Update(30);
    CHECK(changed && d.isOffscreen, "after veto clear, sample 3: offscreen");
}

// ---------------------------------------------------------------------------
// 8. Top-app veto forces immediate recovery from false offscreen
// ---------------------------------------------------------------------------
static void test_topapp_veto_forces_recovery() {
    printf("[test] top-app veto forces immediate recovery\n");
    OffscreenDetector d;

    // Enter offscreen normally
    d.Update(30);
    d.Update(30);
    d.Update(30);
    assert(d.isOffscreen);

    // Top-app suddenly becomes active (user unlocked the phone)
    d.topappNr = 15;
    d.topappValid = true;

    bool changed = d.Update(25); // restricted still high
    CHECK(changed && !d.isOffscreen, "top-app veto forces immediate recovery");
}

// ---------------------------------------------------------------------------
// 9. Before first top-app sample, veto is inactive (topappValid=false)
// ---------------------------------------------------------------------------
static void test_topapp_invalid_no_veto() {
    printf("[test] top-app invalid: veto inactive\n");
    OffscreenDetector d;
    // topappValid is false by default
    d.topappNr = 100; // would veto if active

    d.Update(30);
    d.Update(30);
    bool changed = d.Update(30);
    CHECK(changed && d.isOffscreen, "no veto before first top-app sample");
}

// ---------------------------------------------------------------------------
// 10. Interleaved noise around ENTER_THR does not accumulate
// ---------------------------------------------------------------------------
static void test_noisy_boundary() {
    printf("[test] noisy boundary around ENTER_THR\n");
    OffscreenDetector d;
    bool changed;

    // Alternating above/below ENTER_THR
    for (int i = 0; i < 10; i++) {
        changed = d.Update(22); // above
        CHECK(!changed && !d.isOffscreen, "noise: above does not accumulate");
        changed = d.Update(18); // below – resets counter
        CHECK(!changed && !d.isOffscreen, "noise: below resets");
    }
}

// ---------------------------------------------------------------------------
// 11. EXIT_THR boundary: count exactly at EXIT_THR does NOT recover
//        (condition is < EXIT_THR, not <=)
// ---------------------------------------------------------------------------
static void test_exit_threshold_boundary() {
    printf("[test] EXIT_THR boundary\n");
    OffscreenDetector d;

    d.Update(30);
    d.Update(30);
    d.Update(30);
    assert(d.isOffscreen);

    bool changed;
    // Exactly EXIT_THR (8) – should NOT count as recovery
    changed = d.Update(OffscreenDetector::EXIT_THR);
    CHECK(!changed && d.isOffscreen, "count == EXIT_THR: no recovery (stableCount should reset)");

    // Below EXIT_THR – should count
    changed = d.Update(OffscreenDetector::EXIT_THR - 1);
    CHECK(!changed && d.isOffscreen, "count < EXIT_THR (1/3): still offscreen");
    changed = d.Update(OffscreenDetector::EXIT_THR - 1);
    CHECK(!changed && d.isOffscreen, "count < EXIT_THR (2/3): still offscreen");
    changed = d.Update(OffscreenDetector::EXIT_THR - 1);
    CHECK(changed && !d.isOffscreen, "count < EXIT_THR (3/3): recovered");
}

// ---------------------------------------------------------------------------
// 12. ENTER_THR boundary: count exactly at ENTER_THR does NOT enter offscreen
//        (condition is > ENTER_THR, not >=)
// ---------------------------------------------------------------------------
static void test_enter_threshold_boundary() {
    printf("[test] ENTER_THR boundary\n");
    OffscreenDetector d;
    bool changed;

    // Exactly ENTER_THR (20) – should NOT trigger
    changed = d.Update(OffscreenDetector::ENTER_THR);
    CHECK(!changed && !d.isOffscreen, "count == ENTER_THR: no enter (stableCount should reset)");

    // Above ENTER_THR – should count
    changed = d.Update(OffscreenDetector::ENTER_THR + 1);
    CHECK(!changed && !d.isOffscreen, "count > ENTER_THR (1/3): still on-screen");
    changed = d.Update(OffscreenDetector::ENTER_THR + 1);
    CHECK(!changed && !d.isOffscreen, "count > ENTER_THR (2/3): still on-screen");
    changed = d.Update(OffscreenDetector::ENTER_THR + 1);
    CHECK(changed && d.isOffscreen, "count > ENTER_THR (3/3): entered offscreen");
}

// ---------------------------------------------------------------------------
// 13. End-to-end scenario: lock animation false positive + real offscreen
// ---------------------------------------------------------------------------
static void test_lock_animation_scenario() {
    printf("[test] lock animation scenario (end-to-end)\n");
    OffscreenDetector d;

    // User is using phone: restricted ~5, top-app active
    d.topappNr = 20;
    d.topappValid = true;
    for (int i = 0; i < 5; i++) {
        d.Update(5);
    }
    CHECK(!d.isOffscreen, "normal usage: on-screen");

    // User presses power button: lock animation starts
    // restricted jumps to 25 but top-app is still active (animation)
    for (int i = 0; i < 5; i++) {
        d.Update(25);
    }
    CHECK(!d.isOffscreen, "lock animation: top-app veto keeps on-screen");

    // Animation finishes, screen really off: top-app drops
    d.topappNr = 0;
    bool changed;
    changed = d.Update(30);
    CHECK(!changed, "real offscreen sample 1");
    changed = d.Update(30);
    CHECK(!changed, "real offscreen sample 2");
    changed = d.Update(30);
    CHECK(changed && d.isOffscreen, "real offscreen sample 3: entered offscreen");
}

// ---------------------------------------------------------------------------
// 14. Recovery scenario: unlock phone
// ---------------------------------------------------------------------------
static void test_unlock_recovery() {
    printf("[test] unlock recovery (end-to-end)\n");
    OffscreenDetector d;

    // Phone is offscreen with high restricted count
    d.Update(30);
    d.Update(30);
    d.Update(30);
    assert(d.isOffscreen);

    // User presses power: screen turns on, top-app becomes active
    d.topappNr = 15;
    d.topappValid = true;

    // Restricted is still high (background services haven't been reprioritized yet)
    bool changed = d.Update(25);
    CHECK(changed && !d.isOffscreen, "unlock: immediate recovery via top-app veto");
}

int main() {
    printf("=== OffscreenDetector regression tests ===\n\n");

    test_normal_offscreen_entry();
    test_normal_offscreen_recovery();
    test_transient_spike_rejected();
    test_short_spike_rejected();
    test_hysteresis_dead_zone();
    test_topapp_veto_blocks_offscreen();
    test_topapp_veto_clears();
    test_topapp_veto_forces_recovery();
    test_topapp_invalid_no_veto();
    test_noisy_boundary();
    test_exit_threshold_boundary();
    test_enter_threshold_boundary();
    test_lock_animation_scenario();
    test_unlock_recovery();

    printf("\n=== Results: %d passed, %d failed ===\n", passed, failed);
    return failed > 0 ? 1 : 0;
}

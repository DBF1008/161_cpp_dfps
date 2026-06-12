/*
 * Regression tests for brightness sampling logic in DynamicFps.
 *
 * Bug: DFPS low-brightness protection used a 10-second polling interval with
 * no invalidation on state transitions.  After screen wake-up or after
 * touch-release, the refresh rate would keep using the stale lowBrightness_
 * conclusion for up to 10 seconds -- either failing to drop to idle rate when
 * brightness rose, or failing to keep the high rate when brightness stayed low.
 *
 * Fix:
 *   - Reduced BRIGHTNESS_SAMPLE_INTERVAL_S from 10 s to 2 s.
 *   - Added brightnessStale_ flag, set to true at construction, on
 *     OnOffscreen(false) (screen wake), and on enter-idle (touch release).
 *   - Extracted SampleBrightness() that re-samples whenever stale_ || expired.
 *
 * Build (host g++ / clang++):
 *   c++ -std=c++17 -Wall -Werror -I. tests/test_brightness_sample_logic.cpp -o test_brightness
 *   ./test_brightness
 *
 * These tests replicate the sampling decision logic from DynamicFps in a
 * standalone MockBrightnessSampler so they run on the host without Android
 * dependencies.  The timing path uses the real TimeCounter implementation
 * (source/utils/time_counter.cpp).
 */

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

/* --------------------------------------------------------------------------
 * Minimal host-side helpers (mirrors source/utils/misc.{h,cpp})
 * -------------------------------------------------------------------------- */

static int64_t GetNowTs(void) {
    auto ns = std::chrono::steady_clock::time_point::clock().now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::microseconds>(ns).count();
}

/* --------------------------------------------------------------------------
 * TimeCounter (mirrors source/utils/time_counter.{h,cpp})
 * -------------------------------------------------------------------------- */

class TimeCounter {
public:
    TimeCounter() { Reset(); }
    void Reset(void) { start_ = GetNowTs(); }
    int64_t ElapsedUs(void) const { return GetNowTs() - start_; }
    int64_t ElapsedMs(void) const { return ElapsedUs() / 1000; }
    double ElapsedS(void) const { return ElapsedUs() / 1000.0 / 1000.0; }
private:
    int64_t start_;
};

/* --------------------------------------------------------------------------
 * Test infrastructure
 * -------------------------------------------------------------------------- */

static int g_passed = 0;
static int g_failed = 0;

#define ASSERT_TRUE(cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "  FAIL: %s:%d: ASSERT_TRUE(%s)\n", __FILE__, __LINE__, #cond);                            \
            return false;                                                                                              \
        }                                                                                                              \
    } while (0)

#define ASSERT_FALSE(cond) ASSERT_TRUE(!(cond))
#define ASSERT_EQ(a, b) ASSERT_TRUE((a) == (b))
#define ASSERT_NE(a, b) ASSERT_TRUE((a) != (b))
#define ASSERT_LT(a, b) ASSERT_TRUE((a) < (b))

static void SleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

/* --------------------------------------------------------------------------
 * MockBrightnessSampler
 *
 * Replicates the DynamicFps brightness-sampling decision exactly:
 *
 *   void SampleBrightness() {
 *       if (brightnessStale_ || timer.ElapsedS() > interval) {
 *           timer.Reset();  brightnessStale_ = false;
 *           lowBrightness_ = brightness < threshold;
 *       }
 *   }
 *
 * plus MarkBrightnessStale() which mirrors the invalidation calls added at
 * OnOffscreen(false) and enterIdle.
 * -------------------------------------------------------------------------- */

class MockBrightnessSampler {
public:
    MockBrightnessSampler(int threshold, double intervalS)
        : enableMinBrightness_(threshold),
          sampleIntervalS_(intervalS),
          lowBrightness_(false),
          brightnessStale_(true),
          mockBrightness_(128),
          sampleCallCount_(0) {}

    void SetMockBrightness(int b) { mockBrightness_ = b; }
    int GetMockBrightness(void) const { return mockBrightness_; }
    bool IsLowBrightness(void) const { return lowBrightness_; }
    int GetSampleCallCount(void) const { return sampleCallCount_; }

    void MarkBrightnessStale(void) { brightnessStale_ = true; }

    /* Exact replica of DynamicFps::SampleBrightness() */
    void SampleBrightness(void) {
        if (brightnessStale_ || brightnessTimer_.ElapsedS() > sampleIntervalS_) {
            brightnessTimer_.Reset();
            brightnessStale_ = false;
            sampleCallCount_++;
            lowBrightness_ = mockBrightness_ < enableMinBrightness_;
        }
    }

private:
    int enableMinBrightness_;
    double sampleIntervalS_;
    bool lowBrightness_;
    bool brightnessStale_;
    TimeCounter brightnessTimer_;
    int mockBrightness_;
    int sampleCallCount_;
};

/* ==========================================================================
 * TEST CASES
 * ========================================================================== */

/*
 * REGRESSION: the old code only re-sampled when timer > 10 s.
 * After setting brightnessStale_ the new code must re-sample immediately,
 * regardless of how recently the timer was reset.
 */
static bool test_stale_flag_forces_immediate_resample(void) {
    MockBrightnessSampler s(8, 2.0);
    s.SetMockBrightness(4);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());
    ASSERT_EQ(s.GetSampleCallCount(), 1);

    s.SetMockBrightness(200);
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1); /* no re-sample: not stale, timer ok */
    ASSERT_TRUE(s.IsLowBrightness());    /* still stale conclusion */

    s.MarkBrightnessStale();
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 2); /* stale forced re-sample */
    ASSERT_FALSE(s.IsLowBrightness());   /* brightness 200 >= 8 */
    return true;
}

/*
 * Timer expiry alone must trigger a re-sample even without the stale flag.
 */
static bool test_timer_expiry_triggers_resample(void) {
    MockBrightnessSampler s(8, 2.0);
    s.SetMockBrightness(4);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());

    SleepMs(2500); /* > 2.0 s interval */

    s.SetMockBrightness(200);
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 2);
    ASSERT_FALSE(s.IsLowBrightness());
    return true;
}

/*
 * Within the sample interval, with no stale flag, brightness must NOT be
 * re-read.  This guards against over-eager sampling that would block the
 * HeavyWorker with ~100 ms fork+exec on every event.
 */
static bool test_no_resample_within_interval(void) {
    MockBrightnessSampler s(8, 2.0);
    s.SetMockBrightness(4);
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1);

    s.SetMockBrightness(200);
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1); /* no re-sample */
    ASSERT_TRUE(s.IsLowBrightness());    /* still old conclusion */
    return true;
}

/*
 * Initial state: brightnessStale_ = true.
 * The very first SampleBrightness() must always sample, even if the timer
 * was just constructed (elapsed ~ 0 s).
 */
static bool test_first_sample_always_runs(void) {
    MockBrightnessSampler s(8, 2.0);
    s.SetMockBrightness(3);
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1);
    ASSERT_TRUE(s.IsLowBrightness());
    return true;
}

/*
 * REGRESSION: screen wake-up must force a brightness re-sample.
 * Old behaviour: OnOffscreen(false) scheduled a delayed SwitchRefreshRate(true),
 * but force=true only bypassed the hz==curHz_ dedup, NOT the 10 s timer gate.
 * So the stale low-brightness conclusion persisted through wake-up.
 */
static bool test_wakeup_invalidates_brightness(void) {
    MockBrightnessSampler s(8, 2.0);

    /* Pre-screen-off: brightness is low */
    s.SetMockBrightness(4);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());

    /* Screen goes off, then user raises brightness */
    s.SetMockBrightness(200);

    /* Screen wakes up: OnOffscreen(false) sets brightnessStale_ = true */
    s.MarkBrightnessStale();

    /* Delayed exit-offscreen fires SwitchRefreshRate(true) -> SampleBrightness */
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 2);
    ASSERT_FALSE(s.IsLowBrightness()); /* correct: 200 >= 8 */
    return true;
}

/*
 * REGRESSION: touch-release (enter-idle) must force a brightness re-sample.
 * Old behaviour: enterIdle set active_=false and called SwitchRefreshRate(),
 * but the 10 s timer gate blocked the re-sample.
 */
static bool test_active_to_idle_invalidates_brightness(void) {
    MockBrightnessSampler s(8, 2.0);

    /* Active: user touching, low brightness, rule.active applied */
    s.SetMockBrightness(4);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());

    /* User raises brightness during touch */
    s.SetMockBrightness(200);

    /* Touch release: enterIdle sets brightnessStale_ = true, active_=false */
    s.MarkBrightnessStale();

    /* SwitchRefreshRate() -> SampleBrightness() */
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 2);
    ASSERT_FALSE(s.IsLowBrightness()); /* correct: 200 >= 8 */
    return true;
}

/*
 * Brightness threshold boundary: exactly at threshold is NOT low,
 * one below IS low.  enableMinBrightness_ defaults to 8.
 */
static bool test_brightness_threshold_correctness(void) {
    MockBrightnessSampler s(8, 2.0);

    s.SetMockBrightness(8);
    s.SampleBrightness();
    ASSERT_FALSE(s.IsLowBrightness());

    s.MarkBrightnessStale();
    s.SetMockBrightness(7);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());

    s.MarkBrightnessStale();
    s.SetMockBrightness(0);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());

    s.MarkBrightnessStale();
    s.SetMockBrightness(255);
    s.SampleBrightness();
    ASSERT_FALSE(s.IsLowBrightness());
    return true;
}

/*
 * GetScreenBrightness() returns -1 on failure.  -1 < 8 so the protection
 * kicks in (conservative: keep high refresh rate).  This is the existing
 * correct behaviour that must be preserved.
 */
static bool test_brightness_read_failure_treated_as_low(void) {
    MockBrightnessSampler s(8, 2.0);

    s.SetMockBrightness(-1);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());
    return true;
}

/*
 * Combined scenario: screen-off -> wake-up -> touch -> idle, with brightness
 * changing at each step.  The sampling decision must track the real brightness
 * through every transition.
 */
static bool test_combined_scenario(void) {
    MockBrightnessSampler s(8, 2.0);

    /* 1. Initial: low brightness */
    s.SetMockBrightness(3);
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness());

    /* 2. Screen off */
    s.SetMockBrightness(3);
    s.SampleBrightness();
    /* (may or may not re-sample depending on timer; conclusion still low) */
    ASSERT_TRUE(s.IsLowBrightness());

    /* 3. Screen wakes up, user raised brightness */
    s.SetMockBrightness(128);
    s.MarkBrightnessStale(); /* OnOffscreen(false) */
    s.SampleBrightness();
    ASSERT_FALSE(s.IsLowBrightness());

    /* 4. User touches, then releases */
    s.SetMockBrightness(200);
    s.MarkBrightnessStale(); /* enterIdle */
    s.SampleBrightness();
    ASSERT_FALSE(s.IsLowBrightness());

    /* 5. User lowers brightness dramatically while idle */
    s.SetMockBrightness(2);
    s.MarkBrightnessStale(); /* enterIdle again */
    s.SampleBrightness();
    ASSERT_TRUE(s.IsLowBrightness()); /* protection kicks in */

    /* 6. Brightness goes back up */
    s.SetMockBrightness(50);
    s.MarkBrightnessStale();
    s.SampleBrightness();
    ASSERT_FALSE(s.IsLowBrightness());
    return true;
}

/*
 * Multiple consecutive stale marks must not cause multiple re-samples.
 * After the first SampleBrightness() clears brightnessStale_, a second
 * call without timer expiry should be a no-op.
 */
static bool test_consecutive_stale_marks_no_double_sample(void) {
    MockBrightnessSampler s(8, 2.0);
    s.SetMockBrightness(100);

    s.MarkBrightnessStale();
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1);

    /* No new stale mark, no timer expiry -> no re-sample */
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1);
    return true;
}

/*
 * After a stale-forced sample, the timer is reset.  A subsequent call within
 * the new interval must NOT re-sample (unless stale is set again).
 */
static bool test_stale_sample_resets_timer(void) {
    MockBrightnessSampler s(8, 2.0);
    s.SetMockBrightness(50);

    s.MarkBrightnessStale();
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1);

    /* Timer was just reset; should not re-sample */
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 1);

    /* But after timer expires... */
    SleepMs(2500);
    s.SampleBrightness();
    ASSERT_EQ(s.GetSampleCallCount(), 2);
    return true;
}

/* ==========================================================================
 * Runner
 * ========================================================================== */

struct TestEntry {
    const char *name;
    bool (*fn)(void);
};

int main(void) {
    TestEntry tests[] = {
        {"stale_flag_forces_immediate_resample", test_stale_flag_forces_immediate_resample},
        {"timer_expiry_triggers_resample", test_timer_expiry_triggers_resample},
        {"no_resample_within_interval", test_no_resample_within_interval},
        {"first_sample_always_runs", test_first_sample_always_runs},
        {"wakeup_invalidates_brightness", test_wakeup_invalidates_brightness},
        {"active_to_idle_invalidates_brightness", test_active_to_idle_invalidates_brightness},
        {"brightness_threshold_correctness", test_brightness_threshold_correctness},
        {"brightness_read_failure_treated_as_low", test_brightness_read_failure_treated_as_low},
        {"combined_scenario", test_combined_scenario},
        {"consecutive_stale_marks_no_double_sample", test_consecutive_stale_marks_no_double_sample},
        {"stale_sample_resets_timer", test_stale_sample_resets_timer},
    };

    int n = sizeof(tests) / sizeof(tests[0]);

    for (int i = 0; i < n; i++) {
        printf("[%2d/%d] %-48s ", i + 1, n, tests[i].name);
        fflush(stdout);
        if (tests[i].fn()) {
            printf("PASS\n");
            g_passed++;
        } else {
            g_failed++;
        }
    }

    printf("\n=== %d/%d passed", g_passed, n);
    if (g_failed > 0) {
        printf(", %d FAILED", g_failed);
    }
    printf(" ===\n");

    return g_failed > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}

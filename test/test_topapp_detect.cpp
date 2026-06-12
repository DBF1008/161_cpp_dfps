/*
 * Regression tests for the dfps foreground-app detection algorithm.
 *
 * Build (host compiler, NOT the Android NDK):
 *     cd build && cmake -DCMAKE_BUILD_TYPE=Debug .. && make dfps_test_topapp
 *
 * Run:
 *     ./runnable/dfps_test_topapp
 */

#include "../source/modules/topapp_detect.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <vector>

// ---------------------------------------------------------------------------
// Minimal test framework
// ---------------------------------------------------------------------------

static int sTestsPassed = 0;
static int sTestsFailed = 0;

#define EXPECT_TRUE(cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "  FAIL: %s  (%s:%d)\n", #cond, __FILE__, __LINE__);                                  \
            ++sTestsFailed;                                                                                            \
        } else {                                                                                                       \
            ++sTestsPassed;                                                                                            \
        }                                                                                                              \
    } while (0)

#define EXPECT_NEAR(a, b, eps) EXPECT_TRUE(std::fabs((a) - (b)) < (eps))

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static std::set<int> S(std::initializer_list<int> il) {
    return std::set<int>(il);
}

// Generate a contiguous range [start, start+count) as a PID set.
static std::set<int> Range(int start, int count) {
    std::set<int> s;
    for (int i = 0; i < count; ++i) {
        s.insert(start + i);
    }
    return s;
}

// ===========================================================================
// 1. CalcJaccardDistance -- pure algorithm tests
// ===========================================================================

static void TestJaccardIdenticalSets() {
    std::printf("  Jaccard: identical sets\n");
    auto a = S({1, 2, 3, 4, 5});
    EXPECT_NEAR(CalcJaccardDistance(a, a), 0.0, 1e-9);
}

static void TestJaccardCompletelyDifferent() {
    std::printf("  Jaccard: completely different sets\n");
    auto a = S({1, 2, 3});
    auto b = S({4, 5, 6});
    EXPECT_NEAR(CalcJaccardDistance(a, b), 1.0, 1e-9);
}

static void TestJaccardPartialOverlap() {
    std::printf("  Jaccard: partial overlap\n");
    auto a = S({1, 2, 3, 4});
    auto b = S({3, 4, 5, 6});
    // intersection = {3,4} = 2,  union = {1,2,3,4,5,6} = 6
    // Jaccard similarity = 2/6 = 0.333,  distance = 0.667
    EXPECT_NEAR(CalcJaccardDistance(a, b), 2.0 / 3.0, 1e-9);
}

static void TestJaccardBothEmpty() {
    std::printf("  Jaccard: both empty\n");
    std::set<int> a, b;
    EXPECT_NEAR(CalcJaccardDistance(a, b), 0.0, 1e-9);
}

static void TestJaccardOneEmpty() {
    std::printf("  Jaccard: one empty\n");
    auto a = S({1, 2, 3});
    std::set<int> b;
    EXPECT_NEAR(CalcJaccardDistance(a, b), 1.0, 1e-9);
    EXPECT_NEAR(CalcJaccardDistance(b, a), 1.0, 1e-9);
}

static void TestJaccardSubsetRelationship() {
    std::printf("  Jaccard: subset relationship\n");
    auto a = S({1, 2, 3, 4, 5});
    auto b = S({1, 2});
    // intersection = 2, union = 5, distance = 1 - 2/5 = 0.6
    EXPECT_NEAR(CalcJaccardDistance(a, b), 0.6, 1e-9);
}

static void TestJaccardSymmetry() {
    std::printf("  Jaccard: symmetry\n");
    auto a = S({10, 20, 30});
    auto b = S({20, 30, 40, 50});
    EXPECT_NEAR(CalcJaccardDistance(a, b), CalcJaccardDistance(b, a), 1e-9);
}

// ===========================================================================
// 2. ComparePidSets -- composite detection decision
// ===========================================================================

static void TestCompareQuickTriggerOnHighDistance() {
    std::printf("  ComparePidSets: quick trigger on high distance\n");
    auto a = Range(100, 30); // PIDs 100..129
    auto b = Range(200, 30); // PIDs 200..229, completely different
    auto d = ComparePidSets(b, a);
    EXPECT_NEAR(d.jaccardDistance, 1.0, 1e-9);
    EXPECT_TRUE(d.quickTrigger);
    EXPECT_TRUE(d.countDelta == 0); // same count but different PIDs!
}

static void TestCompareNoTriggerOnIdentical() {
    std::printf("  ComparePidSets: no trigger on identical sets\n");
    auto a = Range(100, 30);
    auto d = ComparePidSets(a, a);
    EXPECT_NEAR(d.jaccardDistance, 0.0, 1e-9);
    EXPECT_TRUE(!d.quickTrigger);
    EXPECT_TRUE(d.countDelta == 0);
}

static void TestCompareCountDelta() {
    std::printf("  ComparePidSets: count delta accuracy\n");
    auto a = Range(100, 20);
    auto b = Range(100, 35); // 15 more PIDs, same base
    auto d = ComparePidSets(b, a);
    EXPECT_TRUE(d.countDelta == 15);
    // 20 in common, union = 35, distance = 1 - 20/35 ≈ 0.429
    EXPECT_NEAR(d.jaccardDistance, 1.0 - 20.0 / 35.0, 1e-9);
    EXPECT_TRUE(!d.quickTrigger); // below 0.5 threshold
}

// ===========================================================================
// 3. Regression scenarios -- the original bug cases
// ===========================================================================

static void TestRegressionSimilarThreadCountAppSwitch() {
    std::printf("  REGRESSION: app switch with similar thread count\n");
    // BUG: Two apps each have ~30 threads.  Old code used
    //   |newNr - oldNr| > 10  ->  |30 - 30| = 0 <= 10  ->  MISSED!
    //
    // The new algorithm compares PID *sets*, not counts.
    auto appA = Range(1000, 30); // App A: PIDs 1000..1029
    auto appB = Range(2000, 30); // App B: PIDs 2000..2029

    auto diff = ComparePidSets(appB, appA);

    // Jaccard distance = 1.0 (completely disjoint)
    EXPECT_NEAR(diff.jaccardDistance, 1.0, 1e-9);
    // Count delta = 0 (would have been missed by old code)
    EXPECT_TRUE(diff.countDelta == 0);
    // New code correctly triggers quick path
    EXPECT_TRUE(diff.quickTrigger);
}

static void TestRegressionDesktopToAppReturn() {
    std::printf("  REGRESSION: desktop -> app return\n");
    // Launcher:  ~20 threads in the 500..519 range
    // App:       ~25 threads in the 100..124 range
    auto launcher = Range(500, 20);
    auto app = Range(100, 25);

    // Switching from launcher to app
    auto diff = ComparePidSets(app, launcher);
    EXPECT_NEAR(diff.jaccardDistance, 1.0, 1e-9);
    EXPECT_TRUE(diff.quickTrigger);

    // Switching back from app to launcher
    auto diff2 = ComparePidSets(launcher, app);
    EXPECT_NEAR(diff2.jaccardDistance, 1.0, 1e-9);
    EXPECT_TRUE(diff2.quickTrigger);
}

static void TestRegressionSplitScreenTransition() {
    std::printf("  REGRESSION: split-screen primary app swap\n");
    // In split-screen, both apps' threads are in the top-app cpuset.
    // App A threads: 100..129  (30 threads)
    // App B threads: 200..224  (25 threads)
    // When A is primary: mostly A's threads + a few B threads
    // When B is primary: mostly B's threads + a few A threads

    auto aThreads = Range(100, 30);
    auto bThreads = Range(200, 25);

    // A-primary: all of A + 5 from B
    std::set<int> aPrimary = aThreads;
    for (int i = 0; i < 5; ++i) {
        aPrimary.insert(200 + i);
    }
    // B-primary: all of B + 5 from A
    std::set<int> bPrimary = bThreads;
    for (int i = 0; i < 5; ++i) {
        bPrimary.insert(100 + i);
    }

    auto diff = ComparePidSets(bPrimary, aPrimary);
    // aPrimary = {100..129, 200..204} = 35 PIDs
    // bPrimary = {200..224, 100..104} = 30 PIDs
    // intersection = {100..104, 200..204} = 10 PIDs
    // union = 35 + 30 - 10 = 55
    // distance = 1 - 10/55 ≈ 0.818
    EXPECT_TRUE(diff.jaccardDistance > TOPAPP_JACCARD_QUICK_THRESHOLD);
    EXPECT_TRUE(diff.quickTrigger);
}

static void TestRegressionSmallCpusetFluctuation() {
    std::printf("  REGRESSION: small cpuset fluctuation should NOT trigger\n");
    // Same app, but a couple of threads are created/destroyed.
    // This should NOT trigger a quick check (low Jaccard distance).
    auto base = Range(100, 30);
    auto fluctuated = Range(100, 28); // 2 threads exited

    auto diff = ComparePidSets(fluctuated, base);
    // intersection = 28, union = 30, distance = 1 - 28/30 ≈ 0.067
    EXPECT_TRUE(diff.jaccardDistance < 0.1);
    EXPECT_TRUE(!diff.quickTrigger);
}

static void TestRegressionCountDeltaStillTriggers() {
    std::printf("  REGRESSION: large count delta still triggers (slow path)\n");
    // Even when Jaccard distance is below threshold, a large count
    // delta should still trigger the slow path.
    auto base = Range(100, 10);
    auto expanded = Range(100, 30); // 20 more PIDs, all superset

    auto diff = ComparePidSets(expanded, base);
    // intersection = 10, union = 30, distance = 1 - 10/30 ≈ 0.667
    // This IS above threshold, so quick trigger fires
    EXPECT_TRUE(diff.quickTrigger);
    EXPECT_TRUE(std::abs(diff.countDelta) > TOPAPP_COUNT_DIFF_SLOW);

    // Now test a case where distance is below threshold but count delta is large
    // This is harder to construct, but let's try:
    // base: 50 PIDs, expanded: 70 PIDs with 45 in common
    auto base2 = Range(100, 50);
    std::set<int> expanded2 = base2;
    // Remove 5 from base
    for (int i = 0; i < 5; ++i) {
        expanded2.erase(100 + i);
    }
    // Add 25 new
    for (int i = 0; i < 25; ++i) {
        expanded2.insert(200 + i);
    }
    // expanded2: 45 from base + 25 new = 70 PIDs
    auto diff2 = ComparePidSets(expanded2, base2);
    // intersection = 45, union = 50 + 70 - 45 = 75
    // distance = 1 - 45/75 = 0.4 (below 0.5 threshold)
    EXPECT_NEAR(diff2.jaccardDistance, 0.4, 1e-9);
    EXPECT_TRUE(!diff2.quickTrigger);
    // But count delta = 20, which exceeds TOPAPP_COUNT_DIFF_SLOW
    EXPECT_TRUE(std::abs(diff2.countDelta) > TOPAPP_COUNT_DIFF_SLOW);
}

static void TestRegressionEmptyPidListIgnored() {
    std::printf("  REGRESSION: empty PID list handled gracefully\n");
    std::set<int> empty;
    auto app = Range(100, 30);

    // Empty -> app (e.g., first event after boot)
    auto diff = ComparePidSets(app, empty);
    EXPECT_NEAR(diff.jaccardDistance, 1.0, 1e-9);
    EXPECT_TRUE(diff.quickTrigger);

    // App -> empty (shouldn't happen in practice, but test the math)
    auto diff2 = ComparePidSets(empty, app);
    EXPECT_NEAR(diff2.jaccardDistance, 1.0, 1e-9);
    EXPECT_TRUE(diff2.quickTrigger);
}

// ===========================================================================
// 4. ToPidSet helper test
// ===========================================================================

static void TestToPidSetDeduplication() {
    std::printf("  ToPidSet: deduplication\n");
    std::vector<int> pl = {1, 2, 3, 2, 1, 4, 3};
    auto s = ToPidSet(pl);
    EXPECT_TRUE(s.size() == 4);
    EXPECT_TRUE(s.count(1) == 1);
    EXPECT_TRUE(s.count(2) == 1);
    EXPECT_TRUE(s.count(3) == 1);
    EXPECT_TRUE(s.count(4) == 1);
}

static void TestToPidSetEmpty() {
    std::printf("  ToPidSet: empty list\n");
    std::vector<int> pl;
    auto s = ToPidSet(pl);
    EXPECT_TRUE(s.empty());
}

// ===========================================================================
// 5. Edge cases
// ===========================================================================

static void TestSinglePidSet() {
    std::printf("  Edge: single-PID sets\n");
    auto a = S({42});
    auto b = S({99});
    EXPECT_NEAR(CalcJaccardDistance(a, b), 1.0, 1e-9);

    auto c = S({42});
    EXPECT_NEAR(CalcJaccardDistance(a, c), 0.0, 1e-9);
}

static void TestLargePidSets() {
    std::printf("  Edge: large PID sets (500 threads)\n");
    auto a = Range(1000, 500);
    auto b = Range(1500, 500); // completely different
    EXPECT_NEAR(CalcJaccardDistance(a, b), 1.0, 1e-9);

    // 1 thread difference in 500
    auto c = Range(1001, 500); // shifted by 1: {1001..1500}
    // intersection = {1001..1499} = 499, union = 501
    // distance = 1 - 499/501 ≈ 0.004
    auto diff = CalcJaccardDistance(a, c);
    EXPECT_TRUE(diff < 0.01);
    EXPECT_TRUE(diff > 0.0);
}

// ===========================================================================
// Main
// ===========================================================================

int main(void) {
    std::printf("=== topapp_detect regression tests ===\n\n");

    std::printf("[Jaccard Distance]\n");
    TestJaccardIdenticalSets();
    TestJaccardCompletelyDifferent();
    TestJaccardPartialOverlap();
    TestJaccardBothEmpty();
    TestJaccardOneEmpty();
    TestJaccardSubsetRelationship();
    TestJaccardSymmetry();

    std::printf("\n[ComparePidSets]\n");
    TestCompareQuickTriggerOnHighDistance();
    TestCompareNoTriggerOnIdentical();
    TestCompareCountDelta();

    std::printf("\n[Regression Scenarios]\n");
    TestRegressionSimilarThreadCountAppSwitch();
    TestRegressionDesktopToAppReturn();
    TestRegressionSplitScreenTransition();
    TestRegressionSmallCpusetFluctuation();
    TestRegressionCountDeltaStillTriggers();
    TestRegressionEmptyPidListIgnored();

    std::printf("\n[ToPidSet Helper]\n");
    TestToPidSetDeduplication();
    TestToPidSetEmpty();

    std::printf("\n[Edge Cases]\n");
    TestSinglePidSet();
    TestLargePidSets();

    std::printf("\n=== Results: %d passed, %d failed ===\n", sTestsPassed, sTestsFailed);

    return sTestsFailed > 0 ? 1 : 0;
}

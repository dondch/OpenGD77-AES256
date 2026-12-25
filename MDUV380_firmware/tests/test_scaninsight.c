/* Host test of functions/scaninsight.c: the neighbour look-aside walk and the dead-carrier
 * decision the analog VFO scan uses under ENABLE_SCAN_INSIGHT.
 *
 * Build: gcc -O2 -Wall -DENABLE_SCAN_INSIGHT -Iapplication/include -o /tmp/test_scaninsight \
 *          tests/test_scaninsight.c application/source/functions/scaninsight.c && /tmp/test_scaninsight
 */
#include <stdio.h>
#include <string.h>
#include "functions/scaninsight.h"

static int fails = 0;
static void check(int ok, const char *what)
{
    printf("  %s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) { fails++; }
}

#define STEP   1250
#define LOW    43000000
#define CH(n)  (LOW + ((n) * STEP))

/* No-signal readings of the two meters, as measured. */
#define UP_QUIET  33
#define LO_QUIET  20

static scanInsightRange_t range(int channels, int direction)
{
    scanInsightRange_t r = { LOW, CH(channels - 1), STEP, direction };
    return r;
}

static int32_t at;            /* where the radio is tuned */
static uint32_t now = 1000;   /* ms */

static scanInsightVisit_t next(const scanInsightRange_t *r)
{
    return scanInsightNext(at, r, now, &at);
}

/* A scan of channels 0..10 going up from channel 0, walked past the seeding centre:
 * leaves the radio on centre 5 with both floors learned. */
static void startUpwardScan(const scanInsightRange_t *r)
{
    scanInsightScanStart();
    scanInsightCountersReset();
    scanInsightNeighbourMargin = SCAN_INSIGHT_DEFAULT_NEIGHBOUR_MARGIN;
    at = CH(0);
    next(r);                                                 /* centre 2 */
    scanInsightLookAside(true, UP_QUIET, LO_QUIET, false);   /* seeds */
    next(r);                                                 /* 1 */
    next(r);                                                 /* 3 */
    next(r);                                                 /* centre 5 */
}

static void testScanStartSeedsThenWalks(void)
{
    scanInsightRange_t r = range(11, 1);
    scanInsightScanStart();
    at = CH(0);

    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(2), "start on channel 0, which had no look-aside: first centre is channel 2");
    check(scanInsightLookAside(true, UP_QUIET, LO_QUIET, false) == false, "centre RSSI not lifted: the step may end");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(1), "the sample that seeds the floors observed nothing: channel 1 is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_UPPER && at == CH(3), "and channel 3 is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(5), "then the walk jumps three channels, to centre 5");
}

static void testNoLiftJumpsThree(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    scanInsightLookAside(true, UP_QUIET + 2, LO_QUIET - 1, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "no lift on 5: next tune is centre 8");
    check(scanInsightDivertsUp == 1 && scanInsightDivertsDown == 1, "only the two seeding visits were counted as diverts");
}

static void testUpperLiftDivertsUp(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    scanInsightLookAside(true, UP_QUIET + 15, LO_QUIET, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_UPPER && at == CH(6), "upper meter lifts 15 on centre 5: channel 6 is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "after the visit the walk resumes at centre 8");
    check(scanInsightDivertsUp == 2, "divert-up counter");
}

static void testLowerLiftDivertsDown(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    scanInsightLookAside(true, UP_QUIET, LO_QUIET + 15, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(4), "lower meter lifts 15 on centre 5: channel 4 is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "after the visit the walk resumes at centre 8");
    check(scanInsightDivertsDown == 2, "divert-down counter");
}

static void testEachMeterHasItsOwnFloor(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    /* 30 is below the upper meter's resting 33 but 10 above the lower meter's 20. */
    scanInsightLookAside(true, 30, 30, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(4), "both meters read 30: only the lower one has lifted");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "and the upper neighbour is not visited");
}

static void testCentreLiftWins(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    check(scanInsightLookAside(true, UP_QUIET + 15, LO_QUIET + 15, true) == true, "centre and both neighbours lift: the dwell runs on the centre");
    check(at == CH(5), "the radio stays on the centre for that dwell");
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(4), "once the centre's dwell is over, channel 4 is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_UPPER && at == CH(6), "then channel 6");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "then centre 8");
    check(scanInsightStepsKeptCentre == 1, "kept-on-centre counter");
}

static void testCentreCarrierDoesNotTeachTheFloors(void)
{
    scanInsightRange_t r = range(11, 1);
    scanInsightLive_t live;
    startUpwardScan(&r);
    for (int i = 0; i < 40; i++) { scanInsightLookAside(true, UP_QUIET - 6, LO_QUIET - 6, true); }
    scanInsightGetLive(&live, now);
    check(live.floorUpper == 33 && live.floorLower == 20, "40 samples taken under a centre carrier leave both floors where they were");
}

static void testUpperEdge(void)
{
    scanInsightRange_t r = range(11, 1);   /* channels 0..10 */
    startUpwardScan(&r);
    scanInsightLookAside(true, UP_QUIET, LO_QUIET, false);
    next(&r);                                            /* centre 8: observes 7, 8, 9 */
    scanInsightLookAside(true, UP_QUIET, LO_QUIET, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(10), "centre 11 is past the limit but channel 10 is unobserved: centre 10");
    scanInsightLookAside(true, UP_QUIET + 20, LO_QUIET, false);
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(1), "a lift on channel 11, outside the range, is not visited: wrap to centre 1");
}

static void testScanningDownward(void)
{
    scanInsightRange_t r = range(11, -1);
    scanInsightScanStart();
    at = CH(10);

    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "down from channel 10: first centre is channel 8");
    scanInsightLookAside(true, UP_QUIET, LO_QUIET, false);   /* seeds */
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_UPPER && at == CH(9), "going down, the upper neighbour is the one behind: visited first");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(7), "then the lower one");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(5), "then three channels down, centre 5");
    scanInsightLookAside(true, UP_QUIET, LO_QUIET + 15, false);
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(4), "lower lift on centre 5: channel 4 is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(2), "then centre 2");
    scanInsightLookAside(true, UP_QUIET, LO_QUIET, false);
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(0), "centre -1 is below the limit but channel 0 is unobserved: centre 0");
    scanInsightLookAside(true, UP_QUIET, LO_QUIET + 20, false);
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(9), "a lift below the range is not visited: wrap to centre 9");
}

/* One whole pass, wrap to wrap, with nothing on the air. Returns the number of channels
 * that were neither tuned nor under a meter of a sampled centre. */
static int unobservedInOnePass(int channels, int direction)
{
    scanInsightRange_t r = range(channels, direction);
    char seen[32];
    int wraps = 0;
    int unobserved = 0;

    scanInsightScanStart();
    at = (direction > 0) ? CH(0) : CH(channels - 1);
    memset(seen, 0, sizeof(seen));

    for (int i = 0; (i < 200) && (wraps < 2); i++)
    {
        int32_t before = at;
        scanInsightVisit_t v = next(&r);
        int ch = (at - LOW) / STEP;

        if ((v == SCAN_INSIGHT_VISIT_CENTRE) && (((at - before) * direction) <= 0))
        {
            wraps++;
            if (wraps == 1) { memset(seen, 0, sizeof(seen)); }
            if (wraps == 2) { break; }
        }

        seen[ch] = 1;
        if (v == SCAN_INSIGHT_VISIT_CENTRE)
        {
            scanInsightLookAside(true, UP_QUIET, LO_QUIET, false);
            if (i > 0)   /* the very first sample only seeds */
            {
                if (ch > 0) { seen[ch - 1] = 1; }
                if (ch < (channels - 1)) { seen[ch + 1] = 1; }
            }
        }
    }

    for (int ch = 0; ch < channels; ch++) { if (!seen[ch]) { unobserved++; } }
    return ((wraps == 2) ? unobserved : -1);
}

static void testEveryRangeSizeIsCovered(void)
{
    int up = 0, down = 0;
    for (int channels = 1; channels <= 14; channels++)
    {
        up += unobservedInOnePass(channels, 1);
        down += unobservedInOnePass(channels, -1);
    }
    check(up == 0, "ranges of 1 to 14 channels, upward: no channel unvisited and unobserved in a pass");
    check(down == 0, "ranges of 1 to 14 channels, downward: the same");
}

static void testFailedReadVisitsBothNeighbours(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    scanInsightLookAside(false, 0, 0, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(4), "meter read failed on centre 5: channel 4 is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_UPPER && at == CH(6), "and channel 6");
}

static void testCentreWithoutLookAsideIsNotTrusted(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    /* Centre 5 never gets its look-aside (the scan stopped on it before the sample). */
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_LOWER && at == CH(4), "centre 5 left without a look-aside: channel 4, which only it covered, is visited");
    v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(7), "and the next centre is two channels on, so that it covers channel 6");
}

static void testManualStepRestartsTheWalk(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    scanInsightLookAside(true, UP_QUIET, LO_QUIET + 15, false);   /* channel 4 owed */
    at = CH(6);                                                    /* the user stepped on by hand */
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "radio found on channel 6 instead of 5: walk restarts there, no visit back to 4");
}

static void testRememberedDeadCarrierIsNotVisited(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    scanInsightDeadRemember(CH(6), now);
    scanInsightLookAside(true, UP_QUIET + 15, LO_QUIET, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "upper lift comes from a remembered dead carrier on 6: no visit");
}

static void testBaselineTable(void)
{
    uint8_t b = 0;
    check(scanInsightBaselineFor(0x3F, &b) && b == 0xA2, "baseline at RSSI 0x3F is 0xA2");
    check(scanInsightBaselineFor(0x45, &b) && b == 0x98, "baseline at RSSI 0x45 is 0x98");
    check(scanInsightBaselineFor(0x40, &b) && b == 0xA0, "baseline at RSSI 0x40 is interpolated to 0xA0");
    check(scanInsightBaselineFor(0x42, &b) && b == 0x9D, "baseline at RSSI 0x42 is interpolated to 0x9D");
    check(scanInsightBaselineFor(0x3E, &b) == false, "RSSI 0x3E is below the table: not judged");
    check(scanInsightBaselineFor(0x46, &b) == false, "RSSI 0x46 is above the table: not judged");
}

/* All dead-carrier samples below are 20 ms apart, as the scan takes them, against the
 * default 2000 ms window: sample 1 opens a window and sample 101 closes it. */
#define RSSI_STRONG  0x40
static uint8_t withLift(int lift) { return (uint8_t)(0xA0 + lift); }   /* 0xA0 = baseline at 0x40 */

static int feed(uint8_t rssi, uint8_t modulation, int samples)
{
    for (int i = 1; i <= samples; i++)
    {
        if (scanInsightDeadSample(rssi, modulation, 20)) { return i; }
    }
    return 0;
}

static void testWeakCarrierNeverSkipped(void)
{
    scanInsightDeadRestart();
    check(feed(0x36, 0xB6, 1000) == 0, "RSSI 0x36 reading 0xB6 for 20 s: never skipped");
    check(feed(0x3B, 0xB2, 1000) == 0, "RSSI 0x3B at its unmodulated 0xB2 for 20 s: never skipped");
    check(feed(0x50, 0x90, 1000) == 0, "RSSI 0x50, above the measured table, for 20 s: never skipped");
}

static void testQuietCarrierSkippedAtWindowEnd(void)
{
    scanInsightDeadRestart();
    check(feed(RSSI_STRONG, withLift(-1), 1000) == 101, "steady lift -1: skipped at 2000 ms, not before");
    scanInsightDeadRestart();
    check(feed(RSSI_STRONG, withLift(7), 1000) == 101, "steady lift +7, the mean limit itself: skipped at 2000 ms");
}

/* The unmodulated carrier as measured on the bench: 120 samples, lift -1..+12. */
static void testNoisyUnmodulatedSkippedAtWindowEnd(void)
{
    static const int count[14] = { 3, 6, 11, 12, 20, 13, 22, 11, 7, 4, 5, 2, 2, 2 };   /* lift -1 .. +12 */
    int lifts[120];
    int n = 0;
    uint32_t rng = 0x2468ACEu;
    int deadAt = 0;

    for (int v = 0; v < 14; v++) { for (int k = 0; k < count[v]; k++) { lifts[n++] = v - 1; } }
    for (int i = n - 1; i > 0; i--)
    {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        int j = (int)(rng % (uint32_t)(i + 1));
        int tmp = lifts[i]; lifts[i] = lifts[j]; lifts[j] = tmp;
    }

    scanInsightDeadRestart();
    for (int i = 0; (i < 400) && (deadAt == 0); i++)
    {
        if (scanInsightDeadSample(RSSI_STRONG, withLift(lifts[i % n]), 20)) { deadAt = i + 1; }
    }
    check(n == 120, "the bench histogram holds 120 samples");
    check(deadAt == 101, "the measured unmodulated carrier, samples from -1 to +12 in shuffled order: skipped at 2000 ms");
}

static void testModulationNeverSkipped(void)
{
    scanInsightDeadRestart();
    check(feed(RSSI_STRONG, withLift(15), 1000) == 0, "steady lift +15 (2.5 kHz deviation) for 20 s: never skipped");
    check(feed(RSSI_STRONG, withLift(10), 1000) == 0, "steady lift +10, under the peak limit but over the mean limit, for 20 s: never skipped");
    check(feed(RSSI_STRONG, withLift(8), 1000) == 0, "steady lift +8, one over the mean limit, for 20 s: never skipped");
}

static void testSpikeRestartsTheWindow(void)
{
    scanInsightDeadRestart();
    int early = feed(RSSI_STRONG, withLift(4), 99);
    early += scanInsightDeadSample(RSSI_STRONG, withLift(14), 20) ? 1 : 0;
    check(early == 0, "99 samples at +4 then one at +14: not skipped");
    check(feed(RSSI_STRONG, withLift(4), 1000) == 102, "one stray spike decides nothing: the window it spoiled ends, and the next clean one is skipped");

    scanInsightDeadRestart();
    feed(RSSI_STRONG, withLift(4), 50);
    feed(RSSI_STRONG, withLift(14), 3);
    check(feed(RSSI_STRONG, withLift(4), 1000) == 0, "three samples past the peak limit in one window: heard, and 20 s of quiet is not skipped");
    scanInsightDeadRestart();
    check(feed(RSSI_STRONG, withLift(4), 1000) == 101, "on the next carrier the rule starts fresh: skipped at 2000 ms");

    scanInsightDeadRestart();
    feed(RSSI_STRONG, withLift(10), 101);
    check(feed(RSSI_STRONG, withLift(2), 1000) == 0, "a whole window with its mean over the limit also counts as heard: quiet afterwards is not skipped");

    scanInsightDeadRestart();
    feed(RSSI_STRONG, withLift(4), 50);
    scanInsightDeadWindowReset();
    check(feed(RSSI_STRONG, withLift(4), 1000) == 101, "a lost sample restarts the window without marking the carrier heard");

    scanInsightDeadRestart();
    feed(RSSI_STRONG, withLift(4), 99);
    scanInsightDeadSample(RSSI_STRONG, withLift(13), 20);
    check(scanInsightDeadSample(RSSI_STRONG, withLift(4), 20) == true, "a sample at +13, the peak limit itself, does not restart it");
}

static void testUnjudgeableSampleRestartsTheWindow(void)
{
    scanInsightDeadRestart();
    feed(RSSI_STRONG, withLift(4), 99);
    scanInsightDeadSample(0x50, withLift(4), 20);
    check(feed(RSSI_STRONG, withLift(4), 1000) == 101, "one sample with RSSI outside the table restarts the window");
}

static void testLiveWindowReadout(void)
{
    scanInsightLive_t live;
    scanInsightDeadRestart();
    feed(RSSI_STRONG, withLift(4), 11);
    scanInsightDeadSample(RSSI_STRONG, withLift(9), 20);
    scanInsightGetLive(&live, now);
    check(live.deadRunMs == 220 && live.deadSamples == 12, "12 samples in: the window is 220 ms old");
    check(live.deadLiftMean == 4 && live.deadLiftPeak == 9, "its mean lift reads 4 (53 / 12) and its peak 9");
    feed(RSSI_STRONG, withLift(4), 89);
    scanInsightGetLive(&live, now);
    check(live.deadSamples == 0 && live.deadLastMean == 4 && live.deadLastPeak == 9, "after the verdict the finished window's mean and peak stay readable");
}

static void testDeadMemory(void)
{
    scanInsightLive_t live;
    scanInsightScanStart();
    scanInsightCountersReset();
    scanInsightDeadExpirySeconds = 120;

    for (int i = 0; i < 8; i++) { scanInsightDeadRemember(CH(i), 1000u + (uint32_t)i * 1000u); }   /* at 1 s .. 8 s */
    int held = 0;
    for (int i = 0; i < 8; i++) { held += scanInsightDeadIsRemembered(CH(i), 9000) ? 1 : 0; }
    scanInsightGetLive(&live, 9000);
    check(held == 8 && live.deadRemembered == 8, "eight frequencies are remembered");
    scanInsightDeadRemember(CH(3), 9000);
    check(scanInsightDeadIsRemembered(CH(0), 9000) == true, "remembering one twice does not push another out");
    scanInsightDeadRemember(CH(8), 10000);
    check(scanInsightDeadIsRemembered(CH(8), 10000) == true && scanInsightDeadIsRemembered(CH(0), 10000) == false, "the ninth replaces the oldest");
    check(scanInsightDeadSkips == 10, "dead-carrier skip counter");

    check(scanInsightDeadIsRemembered(CH(1), 121999) == true, "channel 1, remembered at 2 s, is still skipped at 121.999 s");
    check(scanInsightDeadIsRemembered(CH(1), 122000) == false, "and forgotten 120 s after it was remembered");
    check(scanInsightDeadIsRemembered(CH(3), 128999) == true && scanInsightDeadIsRemembered(CH(3), 129000) == false, "channel 3 was called dead again at 9 s: its 120 s run from then");
    scanInsightGetLive(&live, 129500);
    check(live.deadRemembered == 1, "at 129.5 s only channel 8, remembered at 10 s, is left");

    scanInsightDeadExpirySeconds = 0;
    check(scanInsightDeadIsRemembered(CH(1), 4000000000u) == true, "expiry 0: nothing is forgotten before the scan ends");
    scanInsightDeadExpirySeconds = 120;

    scanInsightDeadRemember(CH(10), 0xFFFFFF00u);
    check(scanInsightDeadIsRemembered(CH(10), 0x00000100u) == true, "the millisecond clock wrapping does not forget a carrier remembered 512 ms ago");

    scanInsightScanStart();
    check(scanInsightDeadIsRemembered(CH(8), 10000) == false && scanInsightDeadIsRemembered(0, 10000) == false, "a new scan starts with nothing remembered");
}

static void testExpiredDeadCarrierIsVisitedAgain(void)
{
    scanInsightRange_t r = range(11, 1);
    startUpwardScan(&r);
    scanInsightDeadRemember(CH(6), now);
    now += 120000;
    scanInsightLookAside(true, UP_QUIET + 15, LO_QUIET, false);
    scanInsightVisit_t v = next(&r);
    now -= 120000;
    check(v == SCAN_INSIGHT_VISIT_UPPER && at == CH(6), "120 s after channel 6 was called dead, a lift on it earns a visit again");
}

/* The decision logic is tested against a fixed two-point table and a peak limit of 13, so
 * that recalibrating the shipped defaults does not move the expected values. */
static void useTestCalibration(void)
{
    scanInsightBaseline[0] = (scanInsightBaselinePoint_t){ 0x3F, 0xA2 };
    scanInsightBaseline[1] = (scanInsightBaselinePoint_t){ 0x45, 0x98 };
    scanInsightBaselineCount = 2;
    scanInsightDeadPeakLimit = 13;
}

static void testShippedCalibration(void)
{
    uint8_t baseline = 0;

    check(SCAN_INSIGHT_DEFAULT_DEAD_PEAK_LIMIT == 127, "shipped: the peak test is off");
    check((scanInsightEnable & SCAN_INSIGHT_DEAD_CARRIER) == 0, "shipped: the dead-carrier skip starts off");
    check((scanInsightEnable & SCAN_INSIGHT_NEIGHBOUR) != 0, "shipped: the neighbour look-aside starts on");
    check(scanInsightBaselineFor(0x40, &baseline) == false, "shipped table: RSSI 0x40 is below it, not judged");
    check(scanInsightBaselineFor(0x43, &baseline) && (baseline == 0x9C), "shipped table: 0x9C at RSSI 0x43");
    check(scanInsightBaselineFor(0x4A, &baseline) && (baseline == 0x8C), "shipped table: 0x8C at RSSI 0x4A");
    check(scanInsightBaselineFor(0x4B, &baseline) == false, "shipped table: RSSI 0x4B is above it, not judged");
}

int main(void)
{
    testShippedCalibration();
    useTestCalibration();
    testScanStartSeedsThenWalks();
    testNoLiftJumpsThree();
    testUpperLiftDivertsUp();
    testLowerLiftDivertsDown();
    testEachMeterHasItsOwnFloor();
    testCentreLiftWins();
    testCentreCarrierDoesNotTeachTheFloors();
    testUpperEdge();
    testScanningDownward();
    testEveryRangeSizeIsCovered();
    testFailedReadVisitsBothNeighbours();
    testCentreWithoutLookAsideIsNotTrusted();
    testManualStepRestartsTheWalk();
    testRememberedDeadCarrierIsNotVisited();
    testBaselineTable();
    testWeakCarrierNeverSkipped();
    testQuietCarrierSkippedAtWindowEnd();
    testNoisyUnmodulatedSkippedAtWindowEnd();
    testModulationNeverSkipped();
    testSpikeRestartsTheWindow();
    testUnjudgeableSampleRestartsTheWindow();
    testLiveWindowReadout();
    testDeadMemory();
    testExpiredDeadCarrierIsVisitedAgain();
    printf("%s\n", fails ? "FAILED" : "ALL PASS");
    return fails ? 1 : 0;
}

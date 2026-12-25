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

static int32_t at;   /* where the radio is tuned */

static scanInsightVisit_t next(const scanInsightRange_t *r)
{
    return scanInsightNext(at, r, &at);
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
    scanInsightGetLive(&live);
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
    scanInsightDeadRemember(CH(6));
    scanInsightLookAside(true, UP_QUIET + 15, LO_QUIET, false);
    scanInsightVisit_t v = next(&r);
    check(v == SCAN_INSIGHT_VISIT_CENTRE && at == CH(8), "upper lift comes from a remembered dead carrier on 6: no visit");
}

static void testBaselineTable(void)
{
    uint8_t b = 0;
    check(scanInsightBaselineFor(0x3F, &b) && b == 0xA2, "baseline at RSSI 0x3F is 0xA2");
    check(scanInsightBaselineFor(0x45, &b) && b == 0x98, "baseline at RSSI 0x45 is 0x98");
    check(scanInsightBaselineFor(0x42, &b) && b == 0x9D, "baseline at RSSI 0x42 is interpolated to 0x9D");
    check(scanInsightBaselineFor(0x3E, &b) == false, "RSSI 0x3E is below the table: not judged");
    check(scanInsightBaselineFor(0x46, &b) == false, "RSSI 0x46 is above the table: not judged");
}

static int samplesUntilDead(uint8_t rssi, uint8_t modulation, int maxSamples)
{
    for (int i = 1; i <= maxSamples; i++)
    {
        if (scanInsightDeadSample(rssi, modulation, 20)) { return i; }
    }
    return 0;
}

static void testWeakCarrierNeverSkipped(void)
{
    scanInsightDeadRestart();
    check(samplesUntilDead(0x36, 0xB6, 500) == 0, "RSSI 0x36 reading 0xB6 for 10 s: never skipped");
    check(samplesUntilDead(0x3B, 0xB2, 500) == 0, "RSSI 0x3B at its unmodulated 0xB2 for 10 s: never skipped");
    check(samplesUntilDead(0x50, 0x90, 500) == 0, "RSSI 0x50, above the measured table, for 10 s: never skipped");
}

static void testStrongUnmodulatedSkippedAfterFullWindow(void)
{
    scanInsightDeadRestart();
    /* Sample 1 opens the window at 0 ms; sample 76 is 1500 ms after it. */
    check(samplesUntilDead(0x3F, 0xA1, 500) == 76, "RSSI 0x3F reading 0xA1 every 20 ms: skipped at 1500 ms, not before");
    scanInsightDeadRestart();
    check(samplesUntilDead(0x3F, 0xA4, 500) == 76, "0xA4 is within the margin of 2 above the 0xA2 baseline: still unmodulated");
}

static void testModulatedNeverSkipped(void)
{
    scanInsightDeadRestart();
    check(samplesUntilDead(0x3F, 0xA8, 500) == 0, "RSSI 0x3F reading 0xA8 (1 kHz deviation) for 10 s: never skipped");
    check(samplesUntilDead(0x3F, 0xA5, 500) == 0, "0xA5, one count past the margin, for 10 s: never skipped");
}

static void testSpeechPauseRestartsTheWindow(void)
{
    scanInsightDeadRestart();
    int dead = samplesUntilDead(0x3F, 0xA1, 60);          /* 1.2 s of silence */
    dead += scanInsightDeadSample(0x3F, 0xAD, 20) ? 1 : 0; /* one syllable */
    dead += samplesUntilDead(0x3F, 0xA1, 75);              /* 1.48 s of silence */
    check(dead == 0, "1.2 s pause, one modulated sample, 1.48 s pause: not skipped");
    check(scanInsightDeadSample(0x3F, 0xA1, 20) == true, "the pause reaching 1500 ms on its own is skipped");
}

static void testDeadMemory(void)
{
    scanInsightScanStart();
    scanInsightCountersReset();
    for (int i = 0; i < 8; i++) { scanInsightDeadRemember(CH(i)); }
    int held = 0;
    for (int i = 0; i < 8; i++) { held += scanInsightDeadIsRemembered(CH(i)) ? 1 : 0; }
    check(held == 8, "eight frequencies are remembered");
    scanInsightDeadRemember(CH(3));
    check(scanInsightDeadIsRemembered(CH(0)) == true, "remembering one twice does not push another out");
    scanInsightDeadRemember(CH(8));
    check(scanInsightDeadIsRemembered(CH(8)) == true && scanInsightDeadIsRemembered(CH(0)) == false, "the ninth replaces the oldest");
    check(scanInsightDeadSkips == 10, "dead-carrier skip counter");
    scanInsightScanStart();
    check(scanInsightDeadIsRemembered(CH(8)) == false && scanInsightDeadIsRemembered(0) == false, "a new scan starts with nothing remembered");
}

int main(void)
{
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
    testStrongUnmodulatedSkippedAfterFullWindow();
    testModulatedNeverSkipped();
    testSpeechPauseRestartsTheWindow();
    testDeadMemory();
    printf("%s\n", fails ? "FAILED" : "ALL PASS");
    return fails ? 1 : 0;
}

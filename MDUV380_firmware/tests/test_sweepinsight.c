/* Host test of the sweepInsight* half of functions/scaninsight.c: which slot the VFO sweep
 * tunes next, which slots one sample fills, and how a meter reading becomes a trace level.
 *
 * Build: gcc -O2 -Wall -DENABLE_SCAN_INSIGHT -Iapplication/include -o /tmp/test_sweepinsight \
 *          tests/test_sweepinsight.c application/source/functions/scaninsight.c && /tmp/test_sweepinsight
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

#define STEP        1250   /* 12.5 kHz in 10 Hz units */
#define MAX_SLOTS   1700

/* No-signal readings, as measured. */
#define RSSI_QUIET  50
#define UP_QUIET    33
#define LO_QUIET    20

static void start(void)
{
    sweepInsightEnable = 1;
    sweepInsightStart();
}

/* Three quiet samples: every floor is learned and sits on its quiet reading. */
static void learnQuietFloors(void)
{
    sweepInsightPlan_t plan = sweepInsightPlan(0, 160, STEP);
    sweepInsightFill_t fills[3];

    start();
    for (int i = 0; i < 3; i++)
    {
        sweepInsightFills(&plan, true, RSSI_QUIET, UP_QUIET, LO_QUIET, fills);
    }
}

/* Walk one pass from `first` the way the sweep does: plan, sample, move on by what was
 * filled. Returns the retunes it took, or -1 if any plan was wrong: a slot outside the
 * pass, or a slot that is not the next unfilled one (so none is skipped or filled twice). */
static int walkPass(int first, int slotCount, int step)
{
    static unsigned char filled[MAX_SLOTS];
    int next = first;
    int retunes = 0;

    memset(filled, 0, sizeof(filled));

    while (next < slotCount)
    {
        sweepInsightPlan_t plan = sweepInsightPlan(next, slotCount, step);
        sweepInsightFill_t fills[3];
        int count = sweepInsightFills(&plan, true, RSSI_QUIET, UP_QUIET, LO_QUIET, fills);

        if ((plan.centre < 0) || (plan.centre >= slotCount) || (count < 1) || (count > 3))
        {
            return -1;
        }

        for (int i = 0; i < count; i++)
        {
            if ((fills[i].slot != (next + i)) || (fills[i].slot >= slotCount) || filled[fills[i].slot])
            {
                return -1;
            }
            filled[fills[i].slot] = 1;
        }

        next += count;
        retunes++;
    }

    return retunes;
}

static void testPassCoversEverySlotOnce(void)
{
    start();
    check(walkPass(0, 159, STEP) == 53, "159 slots (0 mod 3): every slot once, 53 retunes");
    check(walkPass(0, 160, STEP) == 54, "160 slots (1 mod 3, the 2 MHz span): every slot once, 54 retunes");
    check(walkPass(0, 161, STEP) == 54, "161 slots (2 mod 3): every slot once, 54 retunes");
    check(walkPass(0, 1600, STEP) == 534, "1600 slots (the 20 MHz span): every slot once, 534 retunes");
    check(walkPass(0, 3, STEP) == 1 && walkPass(0, 2, STEP) == 1 && walkPass(0, 1, STEP) == 1, "passes of 3, 2 and 1 slots take one retune each");
    check(walkPass(120, 160, STEP) == 14, "a pass picked up at slot 120 of 160 fills 120..159 once, 14 retunes");
}

static void testPlanShapes(void)
{
    sweepInsightPlan_t p;

    start();
    p = sweepInsightPlan(0, 160, STEP);
    check(p.lookAside && p.centre == 1 && p.lower && p.upper, "three or more slots left: tune the middle one, both meters used");
    p = sweepInsightPlan(156, 160, STEP);
    check(p.lookAside && p.centre == 157 && p.lower && p.upper, "four left: a full triple on 156..158");
    p = sweepInsightPlan(159, 160, STEP);
    check(p.lookAside && p.centre == 159 && !p.lower && !p.upper, "one left: tune it, no meter used");
    p = sweepInsightPlan(159, 161, STEP);
    check(p.lookAside && p.centre == 159 && !p.lower && p.upper, "two left: tune the first, the upper meter fills the last");
    p = sweepInsightPlan(160, 160, STEP);
    check(!p.lookAside && p.centre == 160 && !p.lower && !p.upper, "none left: the plan names the slot it was asked for and fills nothing beside it");
}

static void testOtherSpacingIsOneSlotPerRetune(void)
{
    sweepInsightPlan_t p;

    start();
    p = sweepInsightPlan(10, 160, 625);
    check(!p.lookAside && p.centre == 10 && !p.lower && !p.upper, "6.25 kHz spacing: the plan is the slot asked for, nothing else");
    p = sweepInsightPlan(10, 160, 2500);
    check(!p.lookAside && p.centre == 10 && !p.lower && !p.upper, "25 kHz spacing: the same");
    check(walkPass(0, 160, 625) == 160, "6.25 kHz spacing: 160 slots take 160 retunes");

    sweepInsightEnable = 0;
    p = sweepInsightPlan(10, 160, STEP);
    check(!p.lookAside && p.centre == 10 && !p.lower && !p.upper, "switched off at 12.5 kHz: the plan is the slot asked for");
    check(walkPass(0, 160, STEP) == 160, "switched off: 160 slots take 160 retunes");
    sweepInsightEnable = 1;
}

static void testConversion(void)
{
#define UP(lift)  sweepInsightSlotLevel(50, (uint8_t)(33 + (lift)), 33, SWEEP_INSIGHT_METER_UPPER)
#define LO(lift)  sweepInsightSlotLevel(50, (uint8_t)(20 + (lift)), 20, SWEEP_INSIGHT_METER_LOWER)
    check(UP(0) == 50 && LO(0) == 50, "either meter on its floor gives the RSSI floor");
    check(UP(8) == 58 && UP(15) == 65 && UP(16) == 66, "upper meter: one for one up to a lift of 16");
    check(UP(19) == 74 && UP(26) == 82, "upper meter: +19 shows +24 and +26 shows +32, where RSSI has stepped up");
    check(UP(30) == 86, "upper meter: slope 1 past the last measured point");
    check(UP(-3) == 47, "upper meter: 3 under its floor gives the RSSI floor - 3");
    check(LO(4) == 56 && LO(8) == 62 && LO(12) == 69, "lower meter: +4, +8, +12 show +6, +12, +19");
    check(LO(10) == 65, "lower meter: between points it is a straight line (+10 shows +15)");
    check(LO(14) == 75 && LO(22) == 82 && LO(25) == 85, "lower meter: +14 shows +25, +22 shows +32, then slope 1");
    check(LO(-4) == 44, "lower meter: under its floor the first segment is continued");
    check(sweepInsightSlotLevel(250, 60, 20, SWEEP_INSIGHT_METER_LOWER) == 255, "the level stops at 255");
    check(sweepInsightSlotLevel(2, 10, 33, SWEEP_INSIGHT_METER_UPPER) == 0, "and at 0");
#undef UP
#undef LO
}

static void testQuietMetersGiveTheRssiFloor(void)
{
    sweepInsightPlan_t plan = sweepInsightPlan(30, 160, STEP);
    sweepInsightFill_t fills[3];

    learnQuietFloors();
    check(sweepInsightFills(&plan, true, RSSI_QUIET + 3, UP_QUIET, LO_QUIET, fills) == 3, "a triple fills three slots");
    check(fills[0].slot == 30 && fills[1].slot == 31 && fills[2].slot == 32, "slots 30, 31, 32 for a tune on 31");
    check(fills[1].level == RSSI_QUIET + 3, "the centre slot is the RSSI reading itself");
    check(fills[0].level == RSSI_QUIET && fills[2].level == RSSI_QUIET, "meters resting at 20 and 33 both give the RSSI floor, 50");
}

static void testNeighbourCarrierLandsOnItsOwnSlot(void)
{
    sweepInsightPlan_t plan = sweepInsightPlan(30, 160, STEP);
    sweepInsightFill_t fills[3];
    learnQuietFloors();
    sweepInsightFills(&plan, true, RSSI_QUIET, UP_QUIET + 15, LO_QUIET, fills);
    check(fills[2].level == RSSI_QUIET + 15 && fills[0].level == RSSI_QUIET, "upper meter +15: the upper slot reads floor + 15, the lower slot the floor");
    check(plan.centre == 31 && fills[2].slot == 32 && fills[1].level == RSSI_QUIET, "that level is filed under slot 32, one above the slot tuned, and the tuned slot stays at the floor");

    learnQuietFloors();
    sweepInsightFills(&plan, true, RSSI_QUIET, UP_QUIET, LO_QUIET + 15, fills);
    check(fills[0].level == RSSI_QUIET + 25 && fills[0].slot == 30 && fills[2].level == RSSI_QUIET, "lower meter +15: slot 30, 12.5 kHz below the tune, reads floor + 25 on its own curve");
}

static void testFailedReadFillsWithTheFloor(void)
{
    sweepInsightPlan_t plan = sweepInsightPlan(30, 160, STEP);
    sweepInsightFill_t fills[3];

    learnQuietFloors();
    check(sweepInsightFills(&plan, false, RSSI_QUIET + 20, 0, 0, fills) == 3, "a failed meter read still fills three slots");
    check(fills[0].level == RSSI_QUIET && fills[2].level == RSSI_QUIET && fills[1].level == RSSI_QUIET + 20, "the neighbours get the RSSI floor, the centre its reading");
}

static void testCentreCarrierDoesNotTeachTheFloors(void)
{
    sweepInsightPlan_t plan = sweepInsightPlan(30, 160, STEP);
    sweepInsightFill_t fills[3];
    sweepInsightLive_t live;

    learnQuietFloors();
    for (int i = 0; i < 20; i++)
    {
        sweepInsightFills(&plan, true, RSSI_QUIET + 30, UP_QUIET + 6, LO_QUIET + 6, fills);
    }
    sweepInsightGetLive(&live);
    check(live.floorUpper == UP_QUIET && live.floorLower == LO_QUIET && live.floorRssi == RSSI_QUIET, "20 samples with a carrier on the centre leave all three floors where they were");
    check(live.lastUpper == UP_QUIET + 6 && live.lastLower == LO_QUIET + 6 && live.lastRssi == RSSI_QUIET + 30, "the last readings are reported as read");
}

static void testFloorsFollowTheBand(void)
{
    sweepInsightPlan_t plan = sweepInsightPlan(30, 160, STEP);
    sweepInsightFill_t fills[3];
    sweepInsightLive_t live;

    learnQuietFloors();
    for (int i = 0; i < 60; i++)
    {
        sweepInsightFills(&plan, true, RSSI_QUIET + 5, UP_QUIET + 5, LO_QUIET + 5, fills);
    }
    sweepInsightGetLive(&live);
    check(live.floorRssi == RSSI_QUIET + 4 && live.floorUpper == UP_QUIET + 4 && live.floorLower == LO_QUIET + 4, "a band 5 counts noisier pulls the floors up to within a count of it");
}

static void testCounters(void)
{
    start();
    walkPass(0, 160, STEP);
    check(sweepInsightRetunes == 54 && sweepInsightSlotsCentre == 54 && sweepInsightSlotsNeighbour == 106, "a 160-slot pass counts 54 retunes, 54 centre slots, 106 neighbour slots");
    sweepInsightCountPlain();
    check(sweepInsightRetunes == 55 && sweepInsightSlotsCentre == 55 && sweepInsightSlotsNeighbour == 106, "a sample taken without the look-aside counts one retune and one centre slot");
    sweepInsightStart();
    check(sweepInsightRetunes == 0 && sweepInsightSlotsCentre == 0 && sweepInsightSlotsNeighbour == 0, "a new sweep starts the counters at zero");
}

static void testFirstSampleSeedsTheFloors(void)
{
    sweepInsightPlan_t plan = sweepInsightPlan(0, 160, STEP);
    sweepInsightFill_t fills[3];
    sweepInsightLive_t live;

    start();
    sweepInsightGetLive(&live);
    check(live.floorUpper == 0 && live.floorLower == 0 && live.floorRssi == 0, "before the first sample the floors read 0, not learned");
    sweepInsightFills(&plan, true, 57, 35, 22, fills);
    check(fills[0].level == 57 && fills[1].level == 57 && fills[2].level == 57, "the first sample has no floors yet: all three slots get the centre reading");
    sweepInsightGetLive(&live);
    check(live.floorUpper == 35 && live.floorLower == 22 && live.floorRssi == 57, "and its readings become the floors");
}

int main(void)
{
    testPassCoversEverySlotOnce();
    testPlanShapes();
    testOtherSpacingIsOneSlotPerRetune();
    testConversion();
    testQuietMetersGiveTheRssiFloor();
    testNeighbourCarrierLandsOnItsOwnSlot();
    testFailedReadFillsWithTheFloor();
    testCentreCarrierDoesNotTeachTheFloors();
    testFloorsFollowTheBand();
    testCounters();
    testFirstSampleSeedsTheFloors();
    printf("%s\n", fails ? "FAILED" : "ALL PASS");
    return fails ? 1 : 0;
}

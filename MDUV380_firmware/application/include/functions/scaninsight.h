/*
 * scaninsight.h — two uses of AT1846S readouts in the analog VFO scan.
 *
 * 1. Neighbour look-aside. Register 0x23 carries level meters for the channels 12.5 kHz
 *    above and below the tuned one. On a 12.5 kHz step the scan therefore tunes every
 *    third channel and reads the two it skipped off those meters. A neighbour whose meter
 *    lifts above its own running floor is owed a visit of its own, with a full dwell and
 *    the stock `noise < squelch` rule. The meter only decides where to look. It never
 *    decides that a signal is there, and it is never what stops the scan.
 *
 * 2. Dead-carrier skip. Register 0x22 hi rises with FM deviation on a strong carrier.
 *    A carrier the scan has stopped on whose reading stays near its unmodulated baseline
 *    for a whole window is a dead carrier or an internal spur: the scan moves on and
 *    remembers the frequency for a while.
 *
 * The VFO sweep uses the same meters to fill three slots of its trace from one retune:
 * see the sweepInsight* half of this file.
 *
 * Pure arithmetic, like scanreject.c: the caller takes the readings and passes them in.
 * Compiles to nothing without ENABLE_SCAN_INSIGHT.
 */
#ifndef _OPENGD77_SCANINSIGHT_H_
#define _OPENGD77_SCANINSIGHT_H_

#include <stdint.h>
#include <stdbool.h>

#if defined(ENABLE_SCAN_INSIGHT)

#define SCAN_INSIGHT_NEIGHBOUR     0x01U
#define SCAN_INSIGHT_DEAD_CARRIER  0x02U

/* The meters answer to a carrier 10..15 kHz off the channel and to nothing at 7.5 or
 * 17.5 kHz, so only this step (10 Hz units) puts the skipped channels under them. */
#define SCAN_INSIGHT_LOOKASIDE_STEP  1250

/* Counts above a meter's own floor that earn the neighbour a visit. A carrier that lifts
 * in-channel RSSI by 14 lifts the meter by 15..20. A wrong visit costs one dwell, a missed
 * one costs a signal, so this sits at the low end, as SCAN_REJECT_DEFAULT_MARGIN does. */
#define SCAN_INSIGHT_DEFAULT_NEIGHBOUR_MARGIN  8

/* The modulation reading of an unmodulated carrier is noisy sample to sample. MEASURED
 * with the scan held, 120 samples each, as lift over the table's baseline:
 *
 *   unmodulated, RSSI 0x40..0x41     -1 .. +12, mean about +4.5, never 3 samples in a
 *                                    row at or under the baseline
 *   FM 1 kHz tone, 2.5 kHz deviation   +15 .. +16
 *   FM 300 Hz tone, 2.5 kHz deviation  +15 .. +23
 *
 * So no single sample can be judged, but a window can: its mean separates the two, and
 * one sample past the peak limit is enough to say something is modulating the carrier.
 * A window is dead when every sample could be judged, none lifted past the peak limit,
 * and the mean lift is at or under the mean limit. */
#define SCAN_INSIGHT_DEFAULT_DEAD_WINDOW_MS   2000
#define SCAN_INSIGHT_DEFAULT_DEAD_MEAN_LIMIT  7
/* 127 switches the peak test off, which is the calibrated default: with the scan held an
 * unmodulated carrier throws samples at +14..+24 in most windows, so any usable peak limit
 * blocks the skip, while the window MEAN separates cleanly. MEASURED 2026-12-25, scan held,
 * 2 s windows, at RSSI 0x41..0x48:
 *
 *   unmodulated                        mean -3 .. +5
 *   100 Hz sub-tone only, 0.6 kHz      mean +1 .. +4   (reads as dead)
 *   FM 1 kHz tone, 1 kHz deviation     mean +8 .. +16
 *   FM 1 kHz tone, 2.5 kHz deviation   mean +16 .. +25
 *
 * The baseline table was measured the same day with the receiver parked (RSSI register ->
 * unmodulated reading): 3B B2, 3D AB, 3F A1, 43 9C, 45 96, 48 91, 4A 8C. Below 0x41 a
 * 1 kHz deviation lifts the reading by less than the mean limit, so the table starts
 * there; above 0x4A it is unmeasured. */
#define SCAN_INSIGHT_DEFAULT_DEAD_PEAK_LIMIT  127

/* A station that sat silent for one window (a repeater tail, a long pause) looks dead
 * too, so a remembered frequency is forgotten after this long. 0 = keep it until the
 * scan ends. */
#define SCAN_INSIGHT_DEFAULT_DEAD_EXPIRY_SECONDS  120

#define SCAN_INSIGHT_BASELINE_POINTS  4
#define SCAN_INSIGHT_DEAD_MEMORY      8

/* Unmodulated modulation reading at a given RSSI register value. Between two points the
 * baseline is interpolated. Outside the table nothing is decided: below it the reading
 * runs into the 0xB6 it shows on noise, above it the baseline is unmeasured, and a
 * baseline guessed too high would call speech unmodulated. */
typedef struct
{
	uint8_t rssi;
	uint8_t baseline;
} scanInsightBaselinePoint_t;

extern uint8_t  scanInsightEnable;            // SCAN_INSIGHT_NEIGHBOUR | SCAN_INSIGHT_DEAD_CARRIER
extern uint8_t  scanInsightNeighbourMargin;
extern uint16_t scanInsightDeadWindowMs;
extern uint8_t  scanInsightDeadMeanLimit;
extern uint8_t  scanInsightDeadPeakLimit;
extern uint16_t scanInsightDeadExpirySeconds;
extern scanInsightBaselinePoint_t scanInsightBaseline[SCAN_INSIGHT_BASELINE_POINTS];
extern uint8_t  scanInsightBaselineCount;

extern uint32_t scanInsightStepsTotal;        // retunes the look-aside planned
extern uint32_t scanInsightStepsKeptCentre;   // centres whose own RSSI lifted, so the dwell ran
extern uint32_t scanInsightDivertsUp;         // visits paid to an upper neighbour
extern uint32_t scanInsightDivertsDown;
extern uint32_t scanInsightDeadSkips;

typedef struct
{
	int32_t low;       // scan limits, inclusive, 10 Hz units
	int32_t high;
	int32_t step;
	int     direction; // +1 up, -1 down
} scanInsightRange_t;

typedef enum
{
	SCAN_INSIGHT_VISIT_CENTRE = 0,  // take a look-aside sample here
	SCAN_INSIGHT_VISIT_UPPER,       // a neighbour paid a visit: full dwell, no look-aside
	SCAN_INSIGHT_VISIT_LOWER
} scanInsightVisit_t;

typedef struct
{
	uint8_t  floorUpper;
	uint8_t  floorLower;
	uint8_t  lastUpper;
	uint8_t  lastLower;
	uint8_t  lastRssi;
	uint8_t  lastModulation;
	uint8_t  lastBaseline;   // 0 when lastRssi was outside the table
	uint16_t deadRunMs;      // the window being gathered: its length so far,
	uint16_t deadSamples;    // its samples,
	int8_t   deadLiftMean;   // their mean lift over the baseline, rounded,
	int8_t   deadLiftPeak;   // and the largest
	int8_t   deadLastMean;   // the same two for the last window that ran to its end
	int8_t   deadLastPeak;
	uint8_t  deadRemembered; // frequencies remembered and not yet expired
} scanInsightLive_t;

/* A scan begins: forget the walk, both meter floors and the dead-carrier memory. */
void scanInsightScanStart(void);
void scanInsightCountersReset(void);

/* Step boundary. `tunedFreq` is where the radio is now. If it is not where the last call
 * sent it (scan start, a manual step), the walk restarts from there. Returns what the
 * next tune is and writes its frequency. `nowMs` is any free-running millisecond clock:
 * it ages the remembered dead carriers, which are not paid a visit. */
scanInsightVisit_t scanInsightNext(int32_t tunedFreq, const scanInsightRange_t *range, uint32_t nowMs, int32_t *nextFreq);

/* Once per centre, at the fast reject's sample point. `centreLifted` is the fast reject's
 * verdict on the centre's own RSSI. Returns true when the dwell should run on the centre
 * and false when the step can end now. The neighbours that lifted are owed a visit either
 * way, after the centre. A failed read, or the sample that seeds the floors, has observed
 * nothing, so both neighbours are owed a visit. */
bool scanInsightLookAside(bool readOk, uint8_t upper, uint8_t lower, bool centreLifted);

/* The unmodulated reading expected at `rssi`. False when rssi is outside the table. */
bool scanInsightBaselineFor(uint8_t rssi, uint8_t *baseline);

/* While the scan is held on a signal: one modulation sample, `elapsedMs` after the last.
 * True at the end of a window that was dead.
 *
 * Each window runs to its end. Dead needs a mean at or under the mean limit and no sample
 * past the peak limit. A window with a higher mean, or with several samples past the peak
 * limit, means the carrier has been heard: from then on it is never called dead, however
 * long it stays quiet, until scanInsightDeadRestart() says the scan is on a new carrier.
 * Without that a station pausing for one window, with only its sub-audible tone up, was
 * skipped and then avoided for the whole expiry time (seen on the bench with a 100 Hz tone
 * at 0.6 kHz). One or two stray samples past the peak limit decide nothing.
 *
 * A sample too weak or too strong to judge only starts the window again. */
bool scanInsightDeadSample(uint8_t rssi, uint8_t modulation, uint16_t elapsedMs);
void scanInsightDeadRestart(void);       // the scan has moved to another frequency
void scanInsightDeadWindowReset(void);   // a sample was lost (failed read): same carrier

void scanInsightDeadRemember(int32_t freq, uint32_t nowMs);
bool scanInsightDeadIsRemembered(int32_t freq, uint32_t nowMs);

void scanInsightGetLive(scanInsightLive_t *live, uint32_t nowMs);

/* ---- the same meters in the VFO sweep ----
 *
 * Where the sweep measures every 12.5 kHz it tunes every third slot and fills the two it
 * skipped from the meters, so one retune yields three slots of the trace. A slot is one
 * measurement position of a pass, numbered 0 .. slotCount-1 from the low edge of the span.
 *
 * Unlike the scan, the sweep draws what the meters say, so a derived slot is an estimate:
 * the meters are not on the RSSI register's scale (they rest near 33 and 20 where RSSI
 * rests near 50), and a slot's level is its meter's lift over that meter's own running
 * floor, put on top of the running floor of the centre RSSI. All three floors are learned
 * from the sweep's own samples, which are taken at one instant after the retune, so a
 * reading that has not finished settling is compared with a floor that had not either. */

/* Meter lift to RSSI lift is not one slope, and not the same for the two meters. MEASURED
 * 2026-12-26 at the sweep's own sample point (about 4 ms after the retune, rssi_ct_u = 1),
 * two ways that agree: with the settle probe at eight carrier levels, and in the running
 * sweep by putting a carrier on a slot of each kind with the look-aside off and on.
 *
 *   carrier's RSSI lift      5    8   13   15   24   28   31
 *   upper meter lift         4    8   12   16   19   22   25
 *   lower meter lift         1    4    8   12   15   19   22
 *
 * The upper meter follows RSSI one for one up to a lift of about 16. Above that RSSI steps
 * up by about 6 at this sample point (it reads the same settled; the AGC has just changed
 * gain) and the meters do not. The lower meter is slower than the upper one and reads
 * about 4 low throughout.
 *
 * On noise all three kinds of slot already sat at the same level (median 43 each); the
 * lower curve's first segment also brings that meter's spread (sd 1.7) up to RSSI's (2.6).
 *
 * The lower meter is still rising fast at this sample point, so at strong levels its lift
 * varied by 2 to 3 counts between runs (12.5 and 17 one day, 12.9 and 14.6 the next, for
 * the same two carriers). Its curve is steep there and is fitted between the runs; expect
 * a strong carrier on a lower-meter slot to show within about 2 of its RSSI level.
 *
 * Each curve is (meter lift, RSSI lift) points joined by straight lines, from the origin.
 * Below zero the first segment is continued, past the last point the slope is 1. */
typedef enum
{
	SWEEP_INSIGHT_METER_LOWER = 0,
	SWEEP_INSIGHT_METER_UPPER
} sweepInsightMeter_t;

#define SWEEP_INSIGHT_CURVE_UPPER  { { 8, 8 }, { 16, 16 }, { 19, 24 }, { 26, 32 } }
#define SWEEP_INSIGHT_CURVE_LOWER  { { 4, 6 }, { 8, 12 }, { 12, 19 }, { 14, 25 }, { 22, 32 } }

/* A reading this far above its floor does not teach the floor, as in the scan. */
#define SWEEP_INSIGHT_FLOOR_MARGIN  8

typedef struct
{
	int16_t centre;     // slot to tune
	bool    lower;      // slot centre-1 is filled from the lower meter
	bool    upper;      // slot centre+1 is filled from the upper meter
	bool    lookAside;  // false: the sweep takes this sample exactly as it does without the look-aside
} sweepInsightPlan_t;

typedef struct
{
	int16_t slot;
	uint8_t level;      // on the RSSI register's scale
} sweepInsightFill_t;

extern uint8_t  sweepInsightEnable;         // 0 = every slot gets its own retune
extern uint32_t sweepInsightRetunes;        // samples the sweep has taken
extern uint32_t sweepInsightSlotsCentre;    // slots filled from the RSSI register
extern uint32_t sweepInsightSlotsNeighbour; // slots filled from a meter

/* The sweep begins, or a bench run does: forget the floors and zero the counters. */
void sweepInsightStart(void);

/* The retune for a pass whose next unfilled slot is `nextSlot`. `slotStep` is the distance
 * between slots in 10 Hz units; anything but 12.5 kHz, or the look-aside switched off,
 * gives a plan for that one slot. Three slots while three are left in the pass; with two
 * left the tune goes on the first and the upper meter fills the last, so no plan reaches
 * outside 0 .. slotCount-1. */
sweepInsightPlan_t sweepInsightPlan(int32_t nextSlot, int32_t slotCount, int32_t slotStep);

/* The sample for `plan`: writes the slots it fills, lowest first, and returns how many.
 * `rssi` is the centre's reading; `upper` and `lower` are the meters, read at the same
 * moment. After a failed read a neighbour slot gets the RSSI floor: nothing was observed. */
uint8_t sweepInsightFills(const sweepInsightPlan_t *plan, bool readOk, uint8_t rssi, uint8_t upper, uint8_t lower, sweepInsightFill_t fills[3]);

/* A meter reading on the RSSI register's scale. */
uint8_t sweepInsightSlotLevel(uint8_t rssiFloor, uint8_t meter, uint8_t meterFloor, sweepInsightMeter_t which);

/* A sample the sweep took without the look-aside: counted, so the two can be compared. */
void sweepInsightCountPlain(void);

typedef struct
{
	uint8_t floorUpper;  // 0 = not learned yet
	uint8_t floorLower;
	uint8_t floorRssi;
	uint8_t lastUpper;
	uint8_t lastLower;
	uint8_t lastRssi;
} sweepInsightLive_t;

void sweepInsightGetLive(sweepInsightLive_t *live);

#endif /* ENABLE_SCAN_INSIGHT */

#endif /* _OPENGD77_SCANINSIGHT_H_ */

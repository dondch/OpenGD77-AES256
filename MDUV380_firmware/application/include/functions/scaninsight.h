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
 *    A carrier the scan has stopped on that stays at its unmodulated reading for a whole
 *    window is a dead carrier or an internal spur: the scan moves on and remembers the
 *    frequency until the scan ends.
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

/* Speech has pauses. The carrier must read unmodulated for this long without a break. */
#define SCAN_INSIGHT_DEFAULT_DEAD_WINDOW_MS  1500

/* Counts above the unmodulated baseline that still count as unmodulated. The reading
 * rises ~5 counts per kHz of deviation, and one count of RSSI jitter moves the
 * interpolated baseline by up to 2. */
#define SCAN_INSIGHT_DEFAULT_DEAD_MARGIN  2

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
extern uint8_t  scanInsightDeadMargin;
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
	uint16_t deadRunMs;
} scanInsightLive_t;

/* A scan begins: forget the walk, both meter floors and the dead-carrier memory. */
void scanInsightScanStart(void);
void scanInsightCountersReset(void);

/* Step boundary. `tunedFreq` is where the radio is now. If it is not where the last call
 * sent it (scan start, a manual step), the walk restarts from there. Returns what the
 * next tune is and writes its frequency. */
scanInsightVisit_t scanInsightNext(int32_t tunedFreq, const scanInsightRange_t *range, int32_t *nextFreq);

/* Once per centre, at the fast reject's sample point. `centreLifted` is the fast reject's
 * verdict on the centre's own RSSI. Returns true when the dwell should run on the centre
 * and false when the step can end now. The neighbours that lifted are owed a visit either
 * way, after the centre. A failed read, or the sample that seeds the floors, has observed
 * nothing, so both neighbours are owed a visit. */
bool scanInsightLookAside(bool readOk, uint8_t upper, uint8_t lower, bool centreLifted);

/* The unmodulated reading expected at `rssi`. False when rssi is outside the table. */
bool scanInsightBaselineFor(uint8_t rssi, uint8_t *baseline);

/* While the scan is held on a signal: one modulation sample, `elapsedMs` after the last.
 * True once the carrier has read unmodulated for the whole window. Any sample that is
 * modulated, or too weak or too strong to judge, starts the window again. */
bool scanInsightDeadSample(uint8_t rssi, uint8_t modulation, uint16_t elapsedMs);
void scanInsightDeadRestart(void);

void scanInsightDeadRemember(int32_t freq);
bool scanInsightDeadIsRemembered(int32_t freq);

void scanInsightGetLive(scanInsightLive_t *live);

#endif /* ENABLE_SCAN_INSIGHT */

#endif /* _OPENGD77_SCANINSIGHT_H_ */

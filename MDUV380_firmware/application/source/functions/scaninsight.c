/*
 * scaninsight.c — see scaninsight.h.
 *
 * No I2C, no timing, no hardware: the caller supplies every reading. That is what lets
 * tests/test_scaninsight.c drive it on the host.
 */
#include "functions/scaninsight.h"

#if defined(ENABLE_SCAN_INSIGHT)

#define OWED_UPPER  0x01U
#define OWED_LOWER  0x02U

/* The dead-carrier skip starts off: it is calibrated on one radio and one band against
 * test signals, has never been run against speech, and skips a carrier that carries only
 * a sub-audible tone. Switch it on with CPS 0xB9. */
uint8_t  scanInsightEnable = SCAN_INSIGHT_NEIGHBOUR;
uint8_t  scanInsightNeighbourMargin = SCAN_INSIGHT_DEFAULT_NEIGHBOUR_MARGIN;
uint16_t scanInsightDeadWindowMs = SCAN_INSIGHT_DEFAULT_DEAD_WINDOW_MS;
uint8_t  scanInsightDeadMeanLimit = SCAN_INSIGHT_DEFAULT_DEAD_MEAN_LIMIT;
uint8_t  scanInsightDeadPeakLimit = SCAN_INSIGHT_DEFAULT_DEAD_PEAK_LIMIT;
uint16_t scanInsightDeadExpirySeconds = SCAN_INSIGHT_DEFAULT_DEAD_EXPIRY_SECONDS;

/* MEASURED, unmodulated carrier: 0xB2 at RSSI 0x3B, 0xA2 at 0x3F, 0x98 at 0x45. The
 * 0x3B point is left out on purpose. Its baseline is 4 counts under the 0xB6 the
 * register shows on noise, which leaves no room to tell modulation from its absence. */
scanInsightBaselinePoint_t scanInsightBaseline[SCAN_INSIGHT_BASELINE_POINTS] =
{
	{ 0x41, 0x9F },
	{ 0x43, 0x9C },
	{ 0x45, 0x96 },
	{ 0x4A, 0x8C },
};
uint8_t  scanInsightBaselineCount = 4;

uint32_t scanInsightStepsTotal = 0;
uint32_t scanInsightStepsKeptCentre = 0;
uint32_t scanInsightDivertsUp = 0;
uint32_t scanInsightDivertsDown = 0;
uint32_t scanInsightDeadSkips = 0;

/* Same estimator as scanreject.c, one instance per meter: the two meters rest ~13 counts
 * apart (upper ~33, lower ~20), so they cannot share a floor. Q8 because an integer IIR
 * on numbers this small never moves; see the note in scanreject.c. */
typedef struct
{
	int32_t  q8;
	uint16_t run;
} meterFloor_t;

#define FLOOR_SHIFT    3
#define FLOOR_RUN_MAX  64   // consecutive lifts after which the floor may move anyway

static meterFloor_t s_floorUpper;
static meterFloor_t s_floorLower;
static bool s_floorsSeeded = false;

static struct
{
	int32_t centre;   // the centre most recently tuned
	int32_t tuned;    // where the last scanInsightNext() sent the radio
	uint8_t owed;     // neighbours of `centre` still owed a visit
	uint8_t owedIfUnsampled; // the neighbour behind `centre`, which only its look-aside covers
	bool    sampled;  // `centre` has had its look-aside, so centre +/- step are observed
	bool    valid;
} s_walk;

static struct
{
	int32_t  freq;       // 0 = free
	uint32_t sinceMs;    // when it was last called dead
} s_deadMemory[SCAN_INSIGHT_DEAD_MEMORY];

/* The window being gathered: a tumbling one, opened by its first sample. */
static struct
{
	uint16_t runMs;
	uint16_t samples;
	int32_t  liftSum;
	int16_t  liftPeak;
	uint8_t  overPeak;   // samples past the peak limit in this window (stops at 255)
	bool     heard;      // this carrier has shown modulation since the scan stopped on it
} s_deadWindow;

/* An unmodulated carrier does throw the odd sample past the peak limit (seen on the bench:
 * one in a few hundred), and speech throws them constantly. So one or two in a window
 * prove nothing either way; this many mean the carrier is modulated. */
#define SCAN_INSIGHT_DEAD_HEARD_SPIKES  3

static scanInsightLive_t s_live;

static bool floorLifted(meterFloor_t *f, uint8_t sample, uint8_t margin, bool learn)
{
	int32_t sampleQ8 = ((int32_t)sample) << 8;
	bool lifted = (((int32_t)sample) >= ((f->q8 >> 8) + (int32_t)margin));

	if (learn && ((lifted == false) || (f->run >= FLOOR_RUN_MAX)))
	{
		f->q8 += ((sampleQ8 - f->q8) >> FLOOR_SHIFT);
	}

	f->run = (uint16_t)(lifted ? (f->run + 1) : 0);

	return lifted;
}

void scanInsightCountersReset(void)
{
	scanInsightStepsTotal = 0;
	scanInsightStepsKeptCentre = 0;
	scanInsightDivertsUp = 0;
	scanInsightDivertsDown = 0;
	scanInsightDeadSkips = 0;
}

void scanInsightScanStart(void)
{
	s_walk.valid = false;
	s_floorsSeeded = false;
	s_floorUpper.run = 0;
	s_floorLower.run = 0;

	for (int i = 0; i < SCAN_INSIGHT_DEAD_MEMORY; i++)
	{
		s_deadMemory[i].freq = 0;
	}

	scanInsightDeadRestart();
}

static bool visitable(int32_t freq, const scanInsightRange_t *range, uint32_t nowMs)
{
	return ((freq >= range->low) && (freq <= range->high) && (scanInsightDeadIsRemembered(freq, nowMs) == false));
}

/* The centre after `c`. A sampled centre has observed c +/- step, so the next one sits
 * three steps on. An unsampled one has observed only itself, so two. When that overshoots
 * the limit but an unobserved channel is still inside it, the centre goes on that channel:
 * its look-aside re-reads one channel already seen and its outer meter points outside the
 * range, where nothing is owed. When nothing unobserved is left, wrap to one step inside
 * the far limit, so that the first look-aside of the pass covers the limit channel too. */
static int32_t nextCentre(int32_t c, bool sampled, const scanInsightRange_t *range)
{
	int32_t advance = (sampled ? 3 : 2) * range->step;
	int32_t firstUnobserved;

	if (range->direction > 0)
	{
		firstUnobserved = c + advance - range->step;

		if ((c < range->low) || (firstUnobserved > range->high))
		{
			return (((range->low + range->step) <= range->high) ? (range->low + range->step) : range->low);
		}

		return (((c + advance) <= range->high) ? (c + advance) : firstUnobserved);
	}

	firstUnobserved = c - advance + range->step;

	if ((c > range->high) || (firstUnobserved < range->low))
	{
		return (((range->high - range->step) >= range->low) ? (range->high - range->step) : range->high);
	}

	return (((c - advance) >= range->low) ? (c - advance) : firstUnobserved);
}

scanInsightVisit_t scanInsightNext(int32_t tunedFreq, const scanInsightRange_t *range, uint32_t nowMs, int32_t *nextFreq)
{
	/* The neighbour behind the direction of travel first, so the walk ends each centre
	 * moving the way the scan is going. */
	const uint8_t order[2] =
	{
		((range->direction > 0) ? OWED_LOWER : OWED_UPPER),
		((range->direction > 0) ? OWED_UPPER : OWED_LOWER)
	};

	if ((s_walk.valid == false) || (tunedFreq != s_walk.tuned))
	{
		s_walk.centre = tunedFreq;
		s_walk.owed = 0;
		s_walk.owedIfUnsampled = 0;
		s_walk.sampled = false;
		s_walk.valid = true;
	}

	scanInsightStepsTotal++;

	s_walk.owed |= s_walk.owedIfUnsampled;
	s_walk.owedIfUnsampled = 0;

	for (int i = 0; i < 2; i++)
	{
		if ((s_walk.owed & order[i]) != 0)
		{
			bool upper = (order[i] == OWED_UPPER);
			int32_t freq = s_walk.centre + (upper ? range->step : -range->step);

			s_walk.owed &= (uint8_t)~order[i];

			if (visitable(freq, range, nowMs))
			{
				if (upper)
				{
					scanInsightDivertsUp++;
				}
				else
				{
					scanInsightDivertsDown++;
				}

				s_walk.tuned = freq;
				*nextFreq = freq;
				return (upper ? SCAN_INSIGHT_VISIT_UPPER : SCAN_INSIGHT_VISIT_LOWER);
			}
		}
	}

	s_walk.centre = nextCentre(s_walk.centre, s_walk.sampled, range);
	s_walk.sampled = false;
	s_walk.owedIfUnsampled = order[0];
	s_walk.tuned = s_walk.centre;
	*nextFreq = s_walk.centre;

	return SCAN_INSIGHT_VISIT_CENTRE;
}

bool scanInsightLookAside(bool readOk, uint8_t upper, uint8_t lower, bool centreLifted)
{
	s_walk.sampled = true;
	s_walk.owedIfUnsampled = 0;

	if (centreLifted)
	{
		scanInsightStepsKeptCentre++;
	}

	if (readOk == false)
	{
		s_walk.owed = (OWED_UPPER | OWED_LOWER);
		return centreLifted;
	}

	s_live.lastUpper = upper;
	s_live.lastLower = lower;

	if (s_floorsSeeded == false)
	{
		s_floorUpper.q8 = ((int32_t)upper) << 8;
		s_floorLower.q8 = ((int32_t)lower) << 8;
		s_floorsSeeded = true;
		s_walk.owed = (OWED_UPPER | OWED_LOWER);
		return centreLifted;
	}

	/* A carrier on the centre moves the AGC, and the meters with it. Those readings are
	 * still tested but they do not teach the floors. */
	s_walk.owed = 0;
	if (floorLifted(&s_floorUpper, upper, scanInsightNeighbourMargin, (centreLifted == false)))
	{
		s_walk.owed |= OWED_UPPER;
	}
	if (floorLifted(&s_floorLower, lower, scanInsightNeighbourMargin, (centreLifted == false)))
	{
		s_walk.owed |= OWED_LOWER;
	}

	return centreLifted;
}

bool scanInsightBaselineFor(uint8_t rssi, uint8_t *baseline)
{
	for (int i = 0; i < scanInsightBaselineCount; i++)
	{
		const scanInsightBaselinePoint_t *a = &scanInsightBaseline[i];

		if (rssi == a->rssi)
		{
			*baseline = a->baseline;
			return true;
		}

		if (((i + 1) < scanInsightBaselineCount) && (rssi > a->rssi) && (rssi < a[1].rssi))
		{
			int32_t span = (int32_t)a[1].rssi - (int32_t)a->rssi;
			int32_t num = ((int32_t)a[1].baseline - (int32_t)a->baseline) * ((int32_t)rssi - (int32_t)a->rssi);
			int32_t delta = ((num >= 0) ? ((num + (span / 2)) / span) : -((-num + (span / 2)) / span));

			*baseline = (uint8_t)((int32_t)a->baseline + delta);
			return true;
		}
	}

	return false;
}

void scanInsightDeadRestart(void)
{
	s_deadWindow.heard = false;
	scanInsightDeadWindowReset();
}

void scanInsightDeadWindowReset(void)
{
	s_deadWindow.overPeak = 0;
	s_deadWindow.runMs = 0;
	s_deadWindow.samples = 0;
	s_deadWindow.liftSum = 0;
	s_deadWindow.liftPeak = 0;
}

static int8_t roundedMean(int32_t sum, int32_t n)
{
	return (int8_t)((n == 0) ? 0 : ((sum >= 0) ? ((sum + (n / 2)) / n) : -((-sum + (n / 2)) / n)));
}

bool scanInsightDeadSample(uint8_t rssi, uint8_t modulation, uint16_t elapsedMs)
{
	uint8_t baseline = 0;
	bool judged = scanInsightBaselineFor(rssi, &baseline);
	int16_t lift = (int16_t)((int16_t)modulation - (int16_t)baseline);

	s_live.lastRssi = rssi;
	s_live.lastModulation = modulation;
	s_live.lastBaseline = (judged ? baseline : 0);

	/* A station that has been heard and then goes quiet is pausing, not dead. Only a
	 * carrier that has shown nothing since the scan stopped on it can be skipped. */
	if ((judged == false) || s_deadWindow.heard)
	{
		scanInsightDeadWindowReset();
		return false;
	}

	if ((lift > (int16_t)scanInsightDeadPeakLimit) && (s_deadWindow.overPeak < 255U))
	{
		s_deadWindow.overPeak++;
	}

	/* The first sample opens the window. Time counts from it, not to it. */
	if (s_deadWindow.samples != 0)
	{
		uint32_t run = (uint32_t)s_deadWindow.runMs + elapsedMs;

		s_deadWindow.runMs = (uint16_t)((run > 0xFFFFU) ? 0xFFFFU : run);
	}

	if ((s_deadWindow.samples == 0) || (lift > s_deadWindow.liftPeak))
	{
		s_deadWindow.liftPeak = lift;
	}
	s_deadWindow.liftSum += lift;
	s_deadWindow.samples++;

	if (s_deadWindow.runMs < scanInsightDeadWindowMs)
	{
		return false;
	}

	/* A whole window. Dead: a low mean and nothing past the peak limit. Heard: a high
	 * mean, or several samples past the peak limit. One or two stray samples with a low
	 * mean settle nothing, and the next window gets to decide. */
	{
		bool lowMean = (s_deadWindow.liftSum <= ((int32_t)scanInsightDeadMeanLimit * (int32_t)s_deadWindow.samples));
		bool dead = (lowMean && (s_deadWindow.overPeak == 0U));

		s_live.deadLastMean = roundedMean(s_deadWindow.liftSum, (int32_t)s_deadWindow.samples);
		s_live.deadLastPeak = (int8_t)((s_deadWindow.liftPeak > 127) ? 127 : s_deadWindow.liftPeak);
		s_deadWindow.heard = ((lowMean == false) || (s_deadWindow.overPeak >= SCAN_INSIGHT_DEAD_HEARD_SPIKES));
		scanInsightDeadWindowReset();
		return dead;
	}
}

static bool deadEntryLive(int i, uint32_t nowMs)
{
	if (s_deadMemory[i].freq == 0)
	{
		return false;
	}

	/* Unsigned subtraction, so the millisecond counter may wrap. */
	return ((scanInsightDeadExpirySeconds == 0) ||
			((uint32_t)(nowMs - s_deadMemory[i].sinceMs) < ((uint32_t)scanInsightDeadExpirySeconds * 1000U)));
}

void scanInsightDeadRemember(int32_t freq, uint32_t nowMs)
{
	int slot = -1;

	scanInsightDeadSkips++;

	for (int i = 0; i < SCAN_INSIGHT_DEAD_MEMORY; i++)
	{
		if (s_deadMemory[i].freq == freq)
		{
			slot = i;
			break;
		}

		if ((slot < 0) && (deadEntryLive(i, nowMs) == false))
		{
			slot = i;
		}
	}

	if (slot < 0)
	{
		slot = 0;
		for (int i = 1; i < SCAN_INSIGHT_DEAD_MEMORY; i++)
		{
			if ((uint32_t)(nowMs - s_deadMemory[i].sinceMs) > (uint32_t)(nowMs - s_deadMemory[slot].sinceMs))
			{
				slot = i;
			}
		}
	}

	s_deadMemory[slot].freq = freq;
	s_deadMemory[slot].sinceMs = nowMs;
}

bool scanInsightDeadIsRemembered(int32_t freq, uint32_t nowMs)
{
	for (int i = 0; i < SCAN_INSIGHT_DEAD_MEMORY; i++)
	{
		if ((s_deadMemory[i].freq == freq) && deadEntryLive(i, nowMs))
		{
			return true;
		}
	}

	return false;
}

void scanInsightGetLive(scanInsightLive_t *live, uint32_t nowMs)
{
	*live = s_live;
	live->floorUpper = (uint8_t)(s_floorsSeeded ? ((s_floorUpper.q8 >> 8) & 0xFF) : 0);
	live->floorLower = (uint8_t)(s_floorsSeeded ? ((s_floorLower.q8 >> 8) & 0xFF) : 0);
	live->deadRunMs = s_deadWindow.runMs;
	live->deadSamples = s_deadWindow.samples;
	live->deadLiftPeak = (int8_t)s_deadWindow.liftPeak;
	live->deadLiftMean = roundedMean(s_deadWindow.liftSum, (int32_t)s_deadWindow.samples);
	live->deadRemembered = 0;

	for (int i = 0; i < SCAN_INSIGHT_DEAD_MEMORY; i++)
	{
		if (deadEntryLive(i, nowMs))
		{
			live->deadRemembered++;
		}
	}
}

/* ---- the VFO sweep ---- */

uint8_t  sweepInsightEnable = 1;
uint32_t sweepInsightRetunes = 0;
uint32_t sweepInsightSlotsCentre = 0;
uint32_t sweepInsightSlotsNeighbour = 0;

/* Not the scan's floors: the sweep holds a different rssi_ct_u and samples at a different
 * moment after the retune, and a floor is only good against readings taken its own way. */
static meterFloor_t s_sweepFloorUpper;
static meterFloor_t s_sweepFloorLower;
static meterFloor_t s_sweepFloorRssi;
static bool s_sweepRssiSeeded = false;
static bool s_sweepMetersSeeded = false;
static uint8_t s_sweepLast[3];   // upper, lower, rssi

void sweepInsightStart(void)
{
	s_sweepRssiSeeded = false;
	s_sweepMetersSeeded = false;
	s_sweepFloorUpper.run = 0;
	s_sweepFloorLower.run = 0;
	s_sweepFloorRssi.run = 0;
	sweepInsightRetunes = 0;
	sweepInsightSlotsCentre = 0;
	sweepInsightSlotsNeighbour = 0;
}

sweepInsightPlan_t sweepInsightPlan(int32_t nextSlot, int32_t slotCount, int32_t slotStep)
{
	sweepInsightPlan_t plan = { (int16_t)nextSlot, false, false, false };
	int32_t left = (slotCount - nextSlot);

	if ((sweepInsightEnable == 0) || (slotStep != SCAN_INSIGHT_LOOKASIDE_STEP) || (nextSlot < 0) || (left <= 0))
	{
		return plan;
	}

	plan.lookAside = true;

	if (left >= 3)
	{
		plan.centre = (int16_t)(nextSlot + 1);
		plan.lower = true;
		plan.upper = true;
	}
	else if (left == 2)
	{
		plan.upper = true;
	}

	return plan;
}

typedef struct
{
	int8_t meter;
	int8_t rssi;
} sweepInsightCurvePoint_t;

static const sweepInsightCurvePoint_t SWEEP_CURVE_UPPER[] = SWEEP_INSIGHT_CURVE_UPPER;
static const sweepInsightCurvePoint_t SWEEP_CURVE_LOWER[] = SWEEP_INSIGHT_CURVE_LOWER;

static int32_t sweepCurve(const sweepInsightCurvePoint_t *curve, int points, int32_t meterLift)
{
	int32_t x0 = 0;
	int32_t y0 = 0;

	if (meterLift <= 0)
	{
		return ((meterLift * curve[0].rssi) / curve[0].meter);
	}

	for (int i = 0; i < points; i++)
	{
		if (meterLift <= curve[i].meter)
		{
			return (y0 + (((meterLift - x0) * (curve[i].rssi - y0)) / (curve[i].meter - x0)));
		}

		x0 = curve[i].meter;
		y0 = curve[i].rssi;
	}

	return (y0 + (meterLift - x0));
}

uint8_t sweepInsightSlotLevel(uint8_t rssiFloor, uint8_t meter, uint8_t meterFloor, sweepInsightMeter_t which)
{
	int32_t meterLift = ((int32_t)meter - (int32_t)meterFloor);
	int32_t lift = ((which == SWEEP_INSIGHT_METER_UPPER)
			? sweepCurve(SWEEP_CURVE_UPPER, (int)(sizeof(SWEEP_CURVE_UPPER) / sizeof(SWEEP_CURVE_UPPER[0])), meterLift)
			: sweepCurve(SWEEP_CURVE_LOWER, (int)(sizeof(SWEEP_CURVE_LOWER) / sizeof(SWEEP_CURVE_LOWER[0])), meterLift));
	int32_t level = ((int32_t)rssiFloor + lift);

	return (uint8_t)((level < 0) ? 0 : ((level > 255) ? 255 : level));
}

void sweepInsightCountPlain(void)
{
	sweepInsightRetunes++;
	sweepInsightSlotsCentre++;
}

uint8_t sweepInsightFills(const sweepInsightPlan_t *plan, bool readOk, uint8_t rssi, uint8_t upper, uint8_t lower, sweepInsightFill_t fills[3])
{
	uint8_t count = 0;
	uint8_t rssiFloor;
	bool centreLifted;

	if (s_sweepRssiSeeded == false)
	{
		s_sweepFloorRssi.q8 = ((int32_t)rssi) << 8;
		s_sweepRssiSeeded = true;
	}

	if (readOk && (s_sweepMetersSeeded == false))
	{
		s_sweepFloorUpper.q8 = ((int32_t)upper) << 8;
		s_sweepFloorLower.q8 = ((int32_t)lower) << 8;
		s_sweepMetersSeeded = true;
	}

	rssiFloor = (uint8_t)((s_sweepFloorRssi.q8 >> 8) & 0xFF);

	if (plan->lower)
	{
		fills[count].slot = (int16_t)(plan->centre - 1);
		fills[count].level = (readOk ? sweepInsightSlotLevel(rssiFloor, lower, (uint8_t)(s_sweepFloorLower.q8 >> 8), SWEEP_INSIGHT_METER_LOWER) : rssiFloor);
		count++;
	}

	fills[count].slot = plan->centre;
	fills[count].level = rssi;
	count++;

	if (plan->upper)
	{
		fills[count].slot = (int16_t)(plan->centre + 1);
		fills[count].level = (readOk ? sweepInsightSlotLevel(rssiFloor, upper, (uint8_t)(s_sweepFloorUpper.q8 >> 8), SWEEP_INSIGHT_METER_UPPER) : rssiFloor);
		count++;
	}

	sweepInsightRetunes++;
	sweepInsightSlotsCentre++;
	sweepInsightSlotsNeighbour += (uint32_t)(count - 1);

	/* The floors learn after the levels are taken, so a level is never measured against a
	 * floor its own reading has already moved. A carrier on the centre moves the AGC and
	 * the meters with it: those readings fill their slots but do not teach the floors. */
	centreLifted = floorLifted(&s_sweepFloorRssi, rssi, SWEEP_INSIGHT_FLOOR_MARGIN, true);
	s_sweepLast[2] = rssi;

	if (readOk)
	{
		(void)floorLifted(&s_sweepFloorUpper, upper, SWEEP_INSIGHT_FLOOR_MARGIN, (centreLifted == false));
		(void)floorLifted(&s_sweepFloorLower, lower, SWEEP_INSIGHT_FLOOR_MARGIN, (centreLifted == false));
		s_sweepLast[0] = upper;
		s_sweepLast[1] = lower;
	}

	return count;
}

void sweepInsightGetLive(sweepInsightLive_t *live)
{
	live->floorUpper = (uint8_t)(s_sweepMetersSeeded ? ((s_sweepFloorUpper.q8 >> 8) & 0xFF) : 0);
	live->floorLower = (uint8_t)(s_sweepMetersSeeded ? ((s_sweepFloorLower.q8 >> 8) & 0xFF) : 0);
	live->floorRssi = (uint8_t)(s_sweepRssiSeeded ? ((s_sweepFloorRssi.q8 >> 8) & 0xFF) : 0);
	live->lastUpper = s_sweepLast[0];
	live->lastLower = s_sweepLast[1];
	live->lastRssi = s_sweepLast[2];
}

#endif /* ENABLE_SCAN_INSIGHT */

/*
 * menuSignalInfo.c — the signal detail screen (ENABLE_SIGNAL_INFO).
 *
 * Live readouts of the received signal taken from the AT1846S: frequency error, RSSI,
 * modulation, the AGC gain step, PLL lock and the level in the two neighbour channels.
 * All but the RSSI come from registers the vendor does not document; their meaning and
 * scales were measured on the bench and are described with AT1846sRxReadouts_t.
 *
 * The receiver has to stay powered for any of it to mean something, so rxPowerSavingTick()
 * holds Eco off for as long as this is the current screen. Nothing is saved or restored.
 */
#include "user_interface/menuSystem.h"

#if defined(ENABLE_SIGNAL_INFO)

#include "hardware/AT1846S.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "functions/rxPowerSaving.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"
#include <stdio.h>
#include <string.h>

#define REDRAW_MS          250U
/* The frequency offset is a 37 ms low-pass that restarts with the receiver and needs about
 * 150 ms to charge; the margin covers the main loop turns before Eco powers the chip up. */
#define SETTLE_MS          250U

#define MARGIN_X           3
#define ROW_FREQ_Y         16
#define ROW_RSSI_Y         33
#define ROW_MOD_Y          50
#define ROW_GAIN_Y         67
#define NEIGHBOUR_TITLE_Y  87
#define NEIGHBOUR_UPPER_Y  99
#define NEIGHBOUR_LOWER_Y  111
#define NEIGHBOUR_BAR_X    44
#define NEIGHBOUR_BAR_MAX  90   // pixels, at 2 per count (about 2 per dB)

/* The modulation reading of an UNMODULATED carrier falls as the carrier gets stronger, so it
 * only means something against the baseline for the present level. Measured points, weakest
 * first; the lift is only shown between the first and the last, where the baseline is known.
 * Recalibrate by editing or adding rows (keep them sorted by rssiRaw).
 *
 * The lift is shown in raw counts, not kHz: on the bench the counts per kHz changed with
 * level (5 at RSSI 0x3F, nearer 10 at 0x45), and a carrier 3 kHz off centre lifts the
 * reading as much as modulation does. */
typedef struct
{
	uint8_t rssiRaw;      // RSSI register (0x1B hi)
	uint8_t unmodulated;  // modulation reading with no modulation at that level
} modulationBaseline_t;

static const modulationBaseline_t MODULATION_BASELINE[] =
{
	{ 0x3B, 0xB2 },
	{ 0x3F, 0xA1 },
	{ 0x45, 0x98 },
};
#define MODULATION_BASELINE_POINTS  (sizeof(MODULATION_BASELINE) / sizeof(MODULATION_BASELINE[0]))

#define GAIN_STEPS  10
/* A copy of the AGC tables AT1846S.c writes to page 1 0x06..0x0F, lowest gain first. The
 * chip reports the entry in use by value, and several values sit at different steps in the
 * two tables, so the bandwidth picks the table. */
static const uint16_t GAIN_TABLE[2][GAIN_STEPS] =
{
	{ 0x0014, 0x020C, 0x0214, 0x030C, 0x0314, 0x0324, 0x0344, 0x1344, 0x1B44, 0x3F44 }, // 12.5 kHz
	{ 0x0024, 0x0214, 0x0224, 0x0314, 0x0324, 0x0344, 0x0384, 0x1384, 0x1B84, 0x3F84 }, // 25 kHz
};

static ticksTimer_t redrawTimer = { 0, 0 };
static ticksTimer_t settleTimer = { 0, 0 };

// Counts above the unmodulated baseline, or -1 where the level is outside the calibrated range.
static int modulationLift(uint8_t modulation, uint8_t rssiRaw)
{
	for (size_t i = 1; i < MODULATION_BASELINE_POINTS; i++)
	{
		const modulationBaseline_t *lo = &MODULATION_BASELINE[i - 1];
		const modulationBaseline_t *hi = &MODULATION_BASELINE[i];

		if ((rssiRaw >= lo->rssiRaw) && (rssiRaw <= hi->rssiRaw))
		{
			int baseline = lo->unmodulated + ((((int)hi->unmodulated - lo->unmodulated) * (rssiRaw - lo->rssiRaw)) / (hi->rssiRaw - lo->rssiRaw));
			int counts = (int)modulation - baseline;

			return ((counts > 0) ? counts : 0);
		}
	}

	return -1;
}

static int gainStep(uint16_t gainWord)
{
	const uint16_t *table = GAIN_TABLE[trxGetBandwidthIs25kHz() ? 1 : 0];

	for (int i = 0; i < GAIN_STEPS; i++)
	{
		if (table[i] == gainWord)
		{
			return i;
		}
	}

	return -1;
}

static void printRow(int16_t y, const char *label, const char *value, themeItem_t valueColour)
{
	displayThemeApply(THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_BG);
	displayPrintCore(MARGIN_X, y, label, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
	displayThemeApply(valueColour, THEME_ITEM_BG);
	displayPrintCore((int16_t)(DISPLAY_SIZE_X - MARGIN_X - (8 * (int16_t)strlen(value))), y, value, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
}

static void drawNeighbour(int16_t y, const char *label, uint8_t level, uint8_t floor)
{
	char buf[8];
	int lift = ((level > floor) ? (level - floor) : 0);
	int width = MIN((lift * 2), NEIGHBOUR_BAR_MAX);

	displayThemeApply(THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_BG);
	displayPrintCore(MARGIN_X, y, label, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);

	if (width > 0)
	{
		displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
		displayFillRect(NEIGHBOUR_BAR_X, y, (int16_t)width, 7, false);
	}

	snprintf(buf, sizeof(buf), "+%d", lift);
	displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	displayPrintCore((int16_t)(DISPLAY_SIZE_X - MARGIN_X - (6 * (int16_t)strlen(buf))), y, buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
}

static void updateScreen(void)
{
	AT1846sRxReadouts_t readouts;
	char buf[SCREEN_LINE_BUFFER_SIZE];
	bool haveReadouts = false;

	if (rxPowerSavingIsRxOn())
	{
		// The CPS task reads and writes the chip from inside a critical section of its own
		taskENTER_CRITICAL();
		haveReadouts = AT1846sReadRxReadouts(&readouts);
		taskEXIT_CRITICAL();
	}

	displayClearBuf();
	menuDisplayTitle("Signal info");

	if (haveReadouts == false)
	{
		displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
		displayPrintCore(0, ROW_MOD_Y, "Receiver off", FONT_SIZE_3, TEXT_ALIGN_CENTER, false);
	}
	else
	{
		uint8_t rssiRaw = trxGetSignalRaw(RADIO_DEVICE_PRIMARY);
		bool hasCarrier = (trxGetNoiseRaw(RADIO_DEVICE_PRIMARY) < trxGetAnalogSquelchThreshold());
		int lift = modulationLift(readouts.modulation, rssiRaw);
		int step = gainStep(readouts.gainWord);
		char gain[12];

		// On noise the offset reads a few hundred Hz of nothing
		if (hasCarrier && ticksTimerHasExpired(&settleTimer))
		{
			snprintf(buf, sizeof(buf), "%u Hz", readouts.freqOffsetHz);
		}
		else
		{
			snprintf(buf, sizeof(buf), "--- Hz");
		}
		printRow(ROW_FREQ_Y, "Freq err", buf, THEME_ITEM_FG_OPTIONS_VALUE);

		snprintf(buf, sizeof(buf), "%d dBm", trxGetRSSIdBm(RADIO_DEVICE_PRIMARY));
		printRow(ROW_RSSI_Y, "RSSI", buf, THEME_ITEM_FG_OPTIONS_VALUE);

		if (lift >= 0)
		{
			snprintf(buf, sizeof(buf), "0x%02X +%d", readouts.modulation, lift);
		}
		else
		{
			snprintf(buf, sizeof(buf), "0x%02X", readouts.modulation);
		}
		printRow(ROW_MOD_Y, "Mod", buf, THEME_ITEM_FG_OPTIONS_VALUE);

		if (step >= 0)
		{
			snprintf(gain, sizeof(gain), "Gain %d/%d", step, (GAIN_STEPS - 1));
		}
		else
		{
			snprintf(gain, sizeof(gain), "Gain %04Xh", readouts.gainWord);
		}
		printRow(ROW_GAIN_Y, gain, (readouts.pllLocked ? "PLL lock" : "PLL UNLK"),
				(readouts.pllLocked ? THEME_ITEM_FG_OPTIONS_VALUE : THEME_ITEM_FG_ERROR_NOTIFICATION));

		displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
		displayPrintCore(MARGIN_X, NEIGHBOUR_TITLE_Y, "Neighbours, over floor", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
		drawNeighbour(NEIGHBOUR_UPPER_Y, "+12.5k", readouts.neighbourUpper, AT1846S_NEIGHBOUR_UPPER_FLOOR);
		drawNeighbour(NEIGHBOUR_LOWER_Y, "-12.5k", readouts.neighbourLower, AT1846S_NEIGHBOUR_LOWER_FLOOR);
	}

	displayThemeResetToDefault();
	displayRender();
	ticksTimerStart(&redrawTimer, REDRAW_MS);
}

menuStatus_t menuSignalInfo(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		menuDataGlobal.numItems = 0;
		ticksTimerStart(&settleTimer, SETTLE_MS);
		updateScreen();
		return MENU_STATUS_SUCCESS;
	}

	if (rxPowerSavingIsRxOn() == false)
	{
		ticksTimerStart(&settleTimer, SETTLE_MS);
	}

	if (ev->hasEvent && (ev->events & KEY_EVENT))
	{
		if (KEYCHECK_SHORTUP(ev->keys, KEY_RED) || KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			menuSystemPopPreviousMenu();
			return MENU_STATUS_SUCCESS;
		}

		if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
		{
			saveQuickkeyMenuIndex(ev->keys.key, menuSystemGetCurrentMenuNumber(), 0, 0);
		}
	}

	if (ticksTimerHasExpired(&redrawTimer) || ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW)))
	{
		updateScreen();
	}

	return MENU_STATUS_SUCCESS;
}

#endif /* ENABLE_SIGNAL_INFO */

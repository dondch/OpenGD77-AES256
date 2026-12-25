/*
 * Copyright (C) 2019      Kai Ludwig, DG4KLU
 * Copyright (C) 2020-2025 Roger Clark, VK3KYY / G4KYF
 *                         Daniel Caujolle-Bert, F1RMB
 *
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
 *    in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden. This includes, without limitation,
 *    incorporation in a commercial product or incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

#ifndef _OPENGD77_AT1846S_H_
#define _OPENGD77_AT1846S_H_

#include "main.h"

#define AT1846_BYTES_PER_COMMAND 3
#define BANDWIDTH_12P5KHZ false
#define BANDWIDTH_25KHZ true

#define AT1846_VOICE_CHANNEL_NONE   0x00
#define AT1846_VOICE_CHANNEL_TONE1  0x10
#define AT1846_VOICE_CHANNEL_TONE2  0x20
#define AT1846_VOICE_CHANNEL_DTMF   0x30
#define AT1846_VOICE_CHANNEL_MIC    0x40

bool radioWriteReg2byte(uint8_t reg, uint8_t val1, uint8_t val2);
bool radioReadReg2byte(uint8_t reg, uint8_t *val1, uint8_t *val2);
bool radioSetClearReg2byteWithMask(uint8_t reg, uint8_t mask1, uint8_t mask2, uint8_t val1, uint8_t val2);
void I2C_AT1846S_send_Settings(const uint8_t settings[][AT1846_BYTES_PER_COMMAND], int numSettings);
void I2C_AT1846_set_register_with_mask(uint8_t reg, uint16_t mask, uint16_t value, uint8_t shift);

#if defined(ENABLE_FAST_SCAN) || defined(ENABLE_SPECTRUM)
/* Register 0x5A is a power-of-two averager, one field per detection quantity. Bits
 * [11:9] are rssi_ct_u, which sets the tracking bandwidth of the RSSI byte in 0x1B to
 * MEASURED 1145 / 2^ct Hz -- the init table's 3 gives 144 Hz.
 *
 * ★ It does NOT touch the noise byte the squelch decides on. That was the first thing
 * checked, because it is the only way this could cost sensitivity: sweeping rssi_ct_u
 * leaves the noise byte's jitter flat (sd 1.51-1.78, no trend) and its false-stop
 * behaviour unchanged. The two fields of 0x5A are independent, so this is a free knob in
 * a way that noise_ct_u is emphatically not. */
#define AT1846S_RSSI_COUNT_STOCK  3

/* Set rssi_ct_u alone, preserving every other field of 0x5A. Cheap to call repeatedly:
 * the masked write reads from registerCache rather than the bus, and an unchanged value
 * is dropped by radioWriteReg2byte()'s per-register cache. */
void AT1846sSetRssiCount(uint8_t count);
#endif

#if defined(ENABLE_FAST_SCAN) || defined(ENABLE_SPECTRUM) || defined(ENABLE_SIGNAL_INFO) || defined(ENABLE_SCAN_INSIGHT)
/* Receive readouts the vendor documents do not mention. Each was found and measured on
 * the bench by varying one property of a test signal at a time (tools/stimhunt.py,
 * tools/adjmeter.py, tools/fsktest.py); the numbers below are those measurements.
 *
 * All of them restart with the receiver: after any RX off/on edge the level readings
 * need ~8 ms and the frequency offset ~150 ms before they mean anything. */
typedef struct
{
	uint16_t freqOffsetHz;   // |carrier - channel centre|. Register 0x20 at 5.14 counts/Hz,
	                         // a single-pole low-pass of ~37 ms. Magnitude only: the chip
	                         // gives no sign. On noise it reads a few hundred Hz.
	uint8_t  neighbourUpper; // 0x23 hi: level 10..15 kHz ABOVE the channel, ~1 count/dB.
	uint8_t  neighbourLower; // 0x23 lo: the same 10..15 kHz BELOW.
	uint8_t  modulation;     // 0x22 hi: rises with FM deviation on a strong carrier
	                         // (0xA1 unmodulated .. 0xB5 at 4 kHz), and reads 0xB6 on
	                         // noise or a weak carrier, so it needs a level gate.
	uint16_t gainWord;       // 0x2C: the AGC gain-table entry in use. 0x1B44 on noise,
	                         // 0x1344 / 0x0344 / 0x0324 as the signal gets stronger.
	bool     pllLocked;      // 0x0D bit 15.
} AT1846sRxReadouts_t;

#define AT1846S_NEIGHBOUR_UPPER_FLOOR  33U   // no-signal reading of neighbourUpper
#define AT1846S_NEIGHBOUR_LOWER_FLOOR  20U   // no-signal reading of neighbourLower
#define AT1846S_MODULATION_NOISE       0xB6U // modulation reading with no usable carrier

bool AT1846sReadRxReadouts(AT1846sRxReadouts_t *out);              // five register reads
bool AT1846sReadNeighbourLevels(uint8_t *upper, uint8_t *lower);   // one register read
bool AT1846sReadModulation(uint8_t *modulation);                   // one register read
bool AT1846sIsPllLocked(void);                                     // one register read
#endif

void AT1846sInit(void);
void AT1846sPostInit(void);
void AT1846sSetBandWidth(bool Is25K);
void AT1846sInvalidateBandwidthCache(void); // after an RX-off write made outside AT1846sSetBandWidth()
void AT1846sSetMode(int mode);
void AT1846sSetRxCSSOff(RadioDevice_t deviceId);
void AT1846sSetRxCTCSS(RadioDevice_t deviceId, uint16_t tone);
void AT1846sSetRxDCS(RadioDevice_t deviceId, uint16_t code, bool inverted);
void AT1846sSetTxCTCSS(uint16_t tone);
void AT1846sSetTxDCS(uint16_t code, bool inverted);

bool AT1846sCheckCSS(uint16_t tone, CodeplugCSSTypes_t type);
bool AT1846sWriteTone1Reg(uint16_t toneFreqVal);
void AT1846sSelectVoiceChannel(uint8_t channel, uint8_t *voiceGainTx, uint16_t *deviation);


#endif /* _OPENGD77_AT1846S_H_ */

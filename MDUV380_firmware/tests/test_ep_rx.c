/* Host test of Enhanced Privacy (RC4) RECEIVE through the real hook (dmr_aes_hook.c): the
 * PI-seeded path, the late-entry bootstrap, the idle MI predictor, silence passthrough, AES/EP
 * slot-type separation, and the clear-call false-positive guard.
 *
 * Voice plaintext is synthetic and encrypted with the dmr_ep.c reference; the late-entry bits fed
 * to the RX path are REAL on-air codewords from the GopherTrunk issue #1187 capture (key 4E77AD0B51,
 * key ID 11), so the bootstrap runs against the radio's own embedded IVs. Driven in the order
 * HR-C6000.c / codecDecode call it: dmrAesRxBurst, dmrAesRxLateEntry, dmrAesRxCodecFrame.
 *
 * Build: gcc -O2 -Wall -Itests/stubs -Iapplication/include -o /tmp/test_ep_rx tests/test_ep_rx.c \
 *          application/source/crypto/dmr_aes_hook.c application/source/crypto/dmr_aes.c \
 *          application/source/crypto/dmr_ep.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "crypto/dmr_aes.h"
#include "crypto/dmr_aes_hook.h"
#include "crypto/dmr_ep.h"
#include "functions/codeplug.h"
#include "functions/ticks.h"
#include "hardware/SPI_Flash.h"

bool SPI_Flash_read(uint32_t a, uint8_t *b, int n) { (void)a; memset(b, 0xFF, (size_t)n); return true; }
bool SPI_Flash_write(uint32_t a, uint8_t *b, int n) { (void)a; (void)b; (void)n; return true; }
bool codeplugGetOpenGD77CustomDataBounded(CodeplugCustomDataType_t t, uint8_t *b, int n) { (void)t; (void)b; (void)n; return false; }
bool codeplugSetOpenGD77CustomData(CodeplugCustomDataType_t t, uint8_t *b, int n) { (void)t; (void)b; (void)n; return false; }
uint32_t ticksGetMillis(void) { static uint32_t t = 0; return t += 60; }

static uint8_t s_keyHint = 0;
uint8_t dmrAesRxKeyHint(void) { return s_keyHint; }

/* ---- real capture vectors (issue #1187) ---- */
static const uint8_t FX_KEY[5] = {0x4E,0x77,0xAD,0x0B,0x51};
static const uint32_t FX_PI_MI = 0x3b77735fU;
static const uint32_t FX_IV[3] = {0x098c9dffU,0x3733775dU,0x8ccc98e9U};
static const uint8_t FX_AIR[3][18][9] = {
 {
  {0xe0,0xea,0xc9,0x44,0x23,0x02,0x97,0xe0,0xac},
  {0x4a,0x03,0xcc,0x38,0x4b,0x0a,0xd7,0x6c,0x5d},
  {0x1b,0x5c,0xec,0xcd,0x5f,0xb4,0xf5,0x39,0xfd},
  {0x52,0xb3,0xc5,0x74,0xac,0x17,0xb3,0x9a,0xcf},
  {0x62,0x9b,0xaf,0x12,0x62,0x94,0xaf,0x9e,0xa3},
  {0x52,0x22,0x74,0x7f,0xab,0x89,0x4c,0x1f,0xfb},
  {0x2f,0xe3,0x0f,0x45,0xe7,0x9e,0x84,0x40,0xc9},
  {0xf9,0xe9,0xa7,0x3f,0xa1,0x20,0xb9,0xf8,0x9d},
  {0xe5,0x86,0xb7,0x68,0x72,0xfc,0x37,0xb5,0x28},
  {0xed,0xcb,0xe5,0x81,0x57,0xf6,0xaf,0xd4,0xf7},
  {0xe9,0xba,0xdd,0x7a,0x26,0x8f,0xea,0xf0,0x1a},
  {0xd0,0x21,0x25,0xec,0x56,0xf2,0x01,0x66,0xab},
  {0x69,0xf8,0xc5,0xaf,0x3a,0x29,0x83,0x97,0xdc},
  {0x9f,0x9d,0x24,0x8a,0x83,0x0d,0x24,0xe2,0x30},
  {0x18,0xeb,0x61,0x43,0xe0,0x19,0xd4,0xa9,0xcb},
  {0x99,0x06,0xc1,0x8b,0xe3,0xd6,0xa0,0x35,0xef},
  {0x89,0xdb,0xde,0xa5,0x39,0x70,0x22,0x52,0xc7},
  {0x05,0xcd,0xb2,0xe0,0x5c,0x41,0x1c,0xcf,0x1b},
 },
 {
  {0x2c,0xd2,0x7c,0x31,0xe9,0x10,0x30,0xb9,0xe2},
  {0xbf,0x63,0xe1,0x09,0x4c,0x86,0x84,0x3d,0x0e},
  {0xf2,0xe4,0xe5,0xac,0x2a,0xfd,0xf9,0xf2,0x56},
  {0x0a,0x76,0x19,0xbe,0xb9,0xf8,0xe6,0x15,0xd0},
  {0x2e,0xd0,0x22,0xb3,0xd6,0x67,0x55,0xf3,0x7e},
  {0x3c,0xb4,0x3d,0x1d,0xc3,0x92,0x41,0x98,0x79},
  {0xd0,0x0a,0x55,0xf4,0x9e,0xb7,0x76,0xff,0x08},
  {0xb1,0xad,0xaf,0x37,0xff,0xb6,0x4f,0x35,0xf0},
  {0x49,0x46,0xf4,0x5a,0x68,0xc6,0x59,0x0b,0x46},
  {0xe3,0x24,0x52,0x43,0xc6,0xd9,0x20,0x50,0x4a},
  {0xa1,0x38,0x7f,0x4c,0x48,0x59,0x0d,0xbd,0x0f},
  {0xdf,0xb6,0x83,0x19,0x9a,0xa2,0x96,0xbc,0xba},
  {0x15,0xc4,0xfb,0x92,0xe7,0xb5,0x30,0x9b,0x24},
  {0x8a,0x47,0xcb,0x9a,0x18,0xd7,0x70,0xc3,0x03},
  {0x0a,0xde,0xe8,0xcd,0x31,0x06,0x59,0x3e,0x67},
  {0x40,0x3a,0xb5,0xe2,0x0a,0xf9,0xb6,0x6f,0x8d},
  {0x7c,0xd0,0x36,0xda,0x20,0x47,0xaf,0x76,0xbf},
  {0xf1,0x29,0x47,0x80,0xcb,0x85,0x72,0xda,0x38},
 },
 {
  {0xde,0xd3,0xe4,0xdf,0xd7,0x6d,0x0b,0xa6,0x4b},
  {0xb4,0xd3,0xef,0xf9,0xff,0xd2,0x4f,0xe0,0x95},
  {0x70,0x85,0x1d,0x8e,0x40,0x91,0xea,0xa7,0x7f},
  {0x59,0x8b,0x4a,0xa2,0xbb,0x52,0x65,0xc2,0xfd},
  {0x81,0x78,0x58,0x9d,0xe6,0xa5,0x7d,0xbc,0x21},
  {0xd5,0xd4,0x51,0x4b,0xbc,0x9d,0x6a,0xf6,0xaf},
  {0x60,0x9b,0x90,0xf3,0x25,0x4d,0x7e,0x4a,0x71},
  {0xf9,0x99,0xdd,0x6c,0x45,0x8b,0xae,0xc4,0x0d},
  {0xcb,0x89,0x13,0x7a,0x06,0xbd,0x13,0x61,0x77},
  {0xc4,0x96,0x15,0xca,0x0f,0xad,0x89,0x78,0xbc},
  {0xc6,0x98,0xa3,0xde,0x6f,0xe3,0x16,0x3f,0x5e},
  {0x76,0x84,0xb1,0x24,0xb2,0x63,0x04,0x59,0x09},
  {0x7c,0x22,0x83,0x56,0x98,0x37,0x04,0xc3,0xd4},
  {0x86,0xc8,0xc7,0xd8,0x4e,0xb8,0xf1,0x3f,0xc2},
  {0xce,0x9c,0x64,0x0a,0x1c,0x8e,0x86,0xd7,0xd3},
  {0x58,0x9a,0xca,0x13,0x87,0x12,0xf8,0x79,0x78},
  {0x70,0x54,0x4e,0x1c,0x9c,0x12,0x96,0x78,0xf0},
  {0x38,0xa1,0x10,0x10,0xd3,0x9f,0x0f,0x48,0x1c},
 },
};

static const uint8_t AESKEY1[32] = {
    0x93,0xa5,0xcf,0x3b,0xda,0xb5,0x58,0xbc, 0xf6,0x1e,0xca,0x57,0x32,0xa8,0x65,0x78,
    0x32,0x39,0x6f,0x67,0x81,0x50,0xe1,0x78, 0x11,0xea,0xa7,0x49,0x1f,0x94,0xb3,0xee };

#define EPSLOT 11
static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint32_t rng = 0x9E3779B9u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static void startRx(void)
{
    dmrAesInit();
    dmrAesSetKeyRam(1, AESKEY1);
    dmrAesSetKeyRamEp(EPSLOT, FX_KEY);
    s_keyHint = 0;
}

static void piBytes(uint8_t alg, uint8_t keyWire, uint32_t mi, uint8_t *o)
{
    o[0] = alg; o[1] = 0x10; o[2] = keyWire;
    o[3] = (uint8_t)(mi >> 24); o[4] = (uint8_t)(mi >> 16); o[5] = (uint8_t)(mi >> 8); o[6] = (uint8_t)mi;
    memset(o + 7, 0, 5);
}

typedef struct { uint16_t pt[18][49]; uint16_t ct[18][49]; } sf_t;
static void makeSuperframe(sf_t *sf, uint32_t mi, int silAt)
{
    uint8_t ks[DMR_EP_SF_KS_BYTES];
    dmr_ep_superframe_keystream(FX_KEY, mi, ks);
    for (int f = 0; f < 18; f++)
    {
        if (f == silAt) { dmr_ambe_set_silence(sf->pt[f]); }
        else { do { for (int i = 0; i < 49; i++) { sf->pt[f][i] = (uint16_t)(rnd() & 1); } } while (dmr_ambe_is_silence(sf->pt[f])); }
        memcpy(sf->ct[f], sf->pt[f], sizeof sf->pt[f]);
        dmr_ep_voice_frame(ks, f, sf->ct[f]);
    }
}

/* Feed one superframe (6 bursts). air[] = the 18 on-air codewords whose late-entry bits the RX
 * reads (NULL = random). Returns how many of the 18 frames came out equal to the plaintext. */
static int feedSuperframe(const sf_t *sf, const uint8_t (*air)[9])
{
    int good = 0;
    for (int seq = 1; seq <= 6; seq++)
    {
        uint8_t b27[27];
        for (int cw = 0; cw < 3; cw++)
        {
            if (air) { memcpy(b27 + cw * 9, air[(seq - 1) * 3 + cw], 9); }
            else { for (int i = 0; i < 9; i++) { b27[cw * 9 + i] = (uint8_t)rnd(); } }
        }
        dmrAesRxBurst(seq);
        dmrAesRxLateEntry(seq, b27);
        for (int idx = 0; idx < 3; idx++)
        {
            int f = (seq - 1) * 3 + idx;
            uint16_t b49[49];
            memcpy(b49, sf->ct[f], sizeof b49);
            dmrAesRxCodecFrame(b49, idx);
            good += (memcmp(b49, sf->pt[f], sizeof b49) == 0);
        }
    }
    return good;
}

static void testPiSeeded(void)
{
    startRx();
    uint8_t pi[12];
    piBytes(DMR_EP_ALG_ID, EPSLOT, FX_PI_MI, pi);        /* plain (non-0xF0) key id, as Motorola sends */
    dmrAesRxPI(pi, 12);
    uint32_t mi = FX_PI_MI;
    for (int sfn = 0; sfn < 3; sfn++)
    {
        sf_t sf;
        makeSuperframe(&sf, mi, sfn == 1 ? 7 : -1);       /* a clear silence frame in the middle one */
        int good = feedSuperframe(&sf, NULL);
        CHECK(good == 18, "PI-seeded EP superframe %d: %d/18 frames decrypted", sfn, good);
        mi = dmr_ep_mi_next(mi);
    }
    dmrAesRxEnd();
}

/* No PI header; the stream's LC says Privacy. Bootstrapped from the REAL on-air late-entry bits. */
static void testLateEntryBootstrap(void)
{
    startRx();
    s_keyHint = EPSLOT;
    uint8_t lc[12] = { 0x00, 0x10, 0x40, 0, 0, 0xC8, 0, 0, 0, 0, 0, 0 };   /* group voice LC, Privacy bit */
    dmrAesRxPI(lc, 12);
    sf_t sf;
    makeSuperframe(&sf, FX_PI_MI, -1);
    feedSuperframe(&sf, FX_AIR[0]);                        /* no key yet; its late entry conveys MI1 */
    for (int sfn = 1; sfn < 3; sfn++)
    {
        makeSuperframe(&sf, FX_IV[sfn - 1], -1);           /* superframe sfn is under the previous IV */
        int good = feedSuperframe(&sf, FX_AIR[sfn]);
        CHECK(good == 18, "late-entry bootstrap superframe %d: %d/18 frames decrypted", sfn, good);
    }
    dmrAesRxEnd();
}

/* No LC seen: the idle predictor must run the EP LFSR so a second real late entry CONFIRMS the first. */
static void testIdlePredictor(void)
{
    startRx();
    s_keyHint = EPSLOT;
    sf_t sf;
    makeSuperframe(&sf, FX_PI_MI, -1);  feedSuperframe(&sf, FX_AIR[0]);
    makeSuperframe(&sf, FX_IV[0], -1);  int g1 = feedSuperframe(&sf, FX_AIR[1]);
    makeSuperframe(&sf, FX_IV[1], -1);  int g2 = feedSuperframe(&sf, FX_AIR[2]);
    CHECK(g1 != 18, "idle: engaged before the confirming late entry");
    CHECK(g2 == 18, "idle predictor bootstrap: %d/18 frames decrypted under the EP MI chain", g2);
    dmrAesRxEnd();
}

static void testSlotTypeSeparation(void)
{
    sf_t sf;
    uint8_t pi[12];
    startRx();
    piBytes(DMR_EP_ALG_ID, 1, FX_PI_MI, pi);               /* EP call naming slot 1, which holds an AES key */
    dmrAesRxPI(pi, 12);
    makeSuperframe(&sf, FX_PI_MI, -1);
    CHECK(feedSuperframe(&sf, NULL) == 0, "EP call on an AES slot must not decrypt");
    dmrAesRxEnd();

    startRx();
    piBytes(0x25, (uint8_t)(0xF0 | EPSLOT), FX_PI_MI, pi); /* AES call naming the EP slot (TYT-style wire id) */
    dmrAesRxPI(pi, 12);
    makeSuperframe(&sf, FX_PI_MI, -1);
    CHECK(feedSuperframe(&sf, NULL) == 0, "AES call on an EP slot must not decrypt");
    dmrAesRxEnd();

    CHECK(dmr_aes_slot_alg(1) == 0x25 && dmr_aes_slot_alg(EPSLOT) == DMR_EP_ALG_ID &&
          dmr_aes_slot_alg(2) == 0 && dmr_aes_slot_alg((uint8_t)(0xF0 | EPSLOT)) == DMR_EP_ALG_ID, "slot alg query");
}

static void testClearCallNeverEngages(void)
{
    startRx();
    s_keyHint = EPSLOT;
    int engaged = 0;
    for (int n = 0; n < 20000; n++)
    {
        for (int seq = 1; seq <= 6; seq++)
        {
            uint8_t b27[27];
            for (int i = 0; i < 27; i++) { b27[i] = (uint8_t)rnd(); }
            uint16_t b49[49], o[49];
            for (int i = 0; i < 49; i++) { b49[i] = o[i] = (uint16_t)(rnd() & 1); }
            dmrAesRxBurst(seq);
            dmrAesRxLateEntry(seq, b27);
            dmrAesRxCodecFrame(b49, 0);
            if (memcmp(b49, o, sizeof b49) != 0) { engaged++; }
        }
    }
    CHECK(engaged == 0, "clear call engaged EP decryption on %d frames", engaged);
}

int main(void)
{
    testPiSeeded();
    testLateEntryBootstrap();
    testIdlePredictor();
    testSlotTypeSeparation();
    testClearCallNeverEngages();
    printf("%s\n", fails ? "=== FAILURES ===" : "ALL PASS");
    return fails ? 1 : 0;
}

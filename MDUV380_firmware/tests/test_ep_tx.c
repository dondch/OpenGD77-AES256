/* Host test of Enhanced Privacy (RC4) TRANSMIT through the real hook (dmr_aes_hook.c).
 *
 * Checks, driving dmrAesTxStart / dmrAesTxBuildPI / dmrAesTxEmbSb / dmrAesTxCodecFrame /
 * dmrAesTxStuffMI exactly as HR-C6000.c + codecEncodeBlock do:
 *   - the slot's key type picks the algorithm (EP slot -> EP, AES slot -> AES unchanged,
 *     empty slot -> clear TX);
 *   - the PI header is "21 10 <plain key id> <MI>" (AES keeps 0xF0|id);
 *   - the burst-F single block decodes to key id + alg 1;
 *   - ciphertext equals the dmr_ep.c reference over a 4-superframe MI chain, silence stays clear;
 *   - the Late-Entry bits TX stuffs decode (Golay+CRC4) to the SAME embedded IVs the real radio
 *     in GopherTrunk issue #1187 sent for the same key/MI: 098c9dff, 3733775d, 8ccc98e9;
 *   - LOOPBACK: TX output fed through our own RX path decrypts back to the plaintext, both
 *     PI-seeded and bootstrapped from late entry alone.
 *
 * Build: gcc -O2 -Wall -Itests/stubs -Iapplication/include -o /tmp/test_ep_tx tests/test_ep_tx.c \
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

/* ---- real capture vectors (issue #1187): key, header MI, the radio's embedded IVs ---- */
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
#define NSF 4
static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static uint32_t rng = 0xC0FFEE11u;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }

static void setKeys(void)
{
    dmrAesInit();
    dmrAesSetKeyRam(1, AESKEY1);
    dmrAesSetKeyRamEp(EPSLOT, FX_KEY);
    s_keyHint = 0;
}

/* dsd-fme BPTC(16x2) single-burst decode (same tables as test_emb_sb.c). Returns the 11-bit payload or -1. */
static int decodeSb(const uint8_t b[4])
{
    static const unsigned char H[16*5] = {
      1,1,1,1,0,1,0,1,1,0,0, 1,0,0,0,0,  0,1,1,1,1,0,1,0,1,1,0, 0,1,0,0,0,
      0,0,1,1,1,1,0,1,0,1,1, 0,0,1,0,0,  1,1,1,0,1,0,1,1,0,0,1, 0,0,0,1,0,
      1,0,1,0,0,1,1,0,1,1,1, 0,0,0,0,1};
    static const uint8_t Bptc[32]  = {0,17,2,19,4,21,6,23,8,25,10,27,12,29,14,31,16,1,18,3,20,5,22,7,24,9,26,11,28,13,30,15};
    static const uint8_t Place[32] = {0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23,8,24,9,25,10,26,11,27,12,28,13,29,14,30,15,31};
    uint8_t in[32], dm[32];
    for (int i = 0; i < 32; i++) { in[i] = (b[i >> 3] >> (7 - (i & 7))) & 1u; }
    for (int i = 0; i < 32; i++) { dm[Place[Bptc[i]]] = in[i]; }
    int syn = 0;
    for (int s = 0; s < 5; s++) { int a = 0; for (int x = 0; x < 16; x++) { a += dm[x] * H[16*s + x]; } syn = (syn << 1) | (a & 1); }
    for (int i = 0; i < 16; i++) { if (dm[i] != dm[i + 16]) { return -1; } }
    if (syn) { return -1; }
    int dec = 0;
    for (int i = 0; i < 11; i++) { dec = (dec << 1) | dm[i]; }
    return dec;
}

static void testAlgSelectionAndSignalling(void)
{
    uint8_t pi[7], sb[4];

    setKeys();
    dmrAesTxStart(EPSLOT, FX_PI_MI);
    CHECK(dmrAesTxActive() == 1, "EP slot: TX active");
    CHECK(dmrAesTxBuildPI(pi) == 7, "EP PI built");
    CHECK(pi[0] == 0x21 && pi[1] == 0x10 && pi[2] == EPSLOT && pi[3] == 0x3B && pi[4] == 0x77 && pi[5] == 0x73 && pi[6] == 0x5F,
          "EP PI bytes: %02X %02X %02X %02X%02X%02X%02X", pi[0], pi[1], pi[2], pi[3], pi[4], pi[5], pi[6]);
    dmr_pi_t p;
    CHECK(dmr_pi_parse(pi, 7, &p) && p.valid && p.alg_id == 0x21 && p.key_id == EPSLOT && p.mi == FX_PI_MI, "EP PI parses back");
    CHECK(dmrAesTxEmbSb(sb) == 1, "EP single block built");
    CHECK(decodeSb(sb) == ((EPSLOT << 3) | 1), "EP single block decodes to key %d alg 1 (got 0x%03X)", EPSLOT, decodeSb(sb));
    dmrAesTxEnd();

    setKeys();
    dmrAesTxStart(1, 0x11223344u);                    /* AES slot: behaviour unchanged */
    CHECK(dmrAesTxActive() == 1 && dmrAesTxBuildPI(pi) == 7, "AES slot: TX active");
    CHECK(pi[0] == 0x25 && pi[1] == 0x10 && pi[2] == 0xF1, "AES PI keeps 0xF0|id: %02X %02X %02X", pi[0], pi[1], pi[2]);
    CHECK(dmrAesTxEmbSb(sb) == 1 && decodeSb(sb) == ((0xF1 << 3) | 5), "AES single block unchanged");
    dmrAesTxEnd();

    setKeys();
    dmrAesTxStart(2, 0x11223344u);                    /* empty slot -> clear TX */
    CHECK(dmrAesTxActive() == 0 && dmrAesTxBuildPI(pi) == 0, "empty slot: clear TX");
    dmrAesTxStart(0, 0);
    CHECK(dmrAesTxActive() == 0, "key 0: clear TX");
}

static uint16_t g_pt[NSF * 18][49], g_ct[NSF * 18][49];
static uint8_t  g_air[NSF * 18][9];

/* Encode NSF superframes of random voice (silence frame at index 23) like codecEncodeBlock. */
static void encodeCall(void)
{
    for (int n = 0; n < NSF * 18; n++)
    {
        if (n == 23) { dmr_ambe_set_silence(g_pt[n]); }
        else { do { for (int i = 0; i < 49; i++) { g_pt[n][i] = (uint16_t)(rnd() & 1); } } while (dmr_ambe_is_silence(g_pt[n])); }
        memcpy(g_ct[n], g_pt[n], sizeof g_pt[n]);
        dmrAesTxCodecFrame(g_ct[n]);
        uint16_t b72[72];
        for (int i = 0; i < 72; i++) { b72[i] = (uint16_t)(rnd() & 1); }
        dmrAesTxStuffMI(b72);
        for (int i = 0; i < 9; i++) { g_air[n][i] = (uint8_t)rnd(); }
        /* the bit positions dmrAesRxLateEntry reads: OTA 71/67 in byte 8, 63/59 in byte 7 */
        g_air[n][8] = (uint8_t)((g_air[n][8] & ~0x11) | (b72[71] ? 0x01 : 0) | (b72[67] ? 0x10 : 0));
        g_air[n][7] = (uint8_t)((g_air[n][7] & ~0x11) | (b72[63] ? 0x01 : 0) | (b72[59] ? 0x10 : 0));
    }
}

static void testCiphertextAndLateEntry(void)
{
    setKeys();
    dmrAesTxStart(EPSLOT, FX_PI_MI);
    encodeCall();
    dmrAesTxEnd();

    uint32_t mi = FX_PI_MI;
    for (int sf = 0; sf < NSF; sf++)
    {
        uint8_t ks[DMR_EP_SF_KS_BYTES];
        dmr_ep_superframe_keystream(FX_KEY, mi, ks);
        int bad = 0;
        for (int f = 0; f < 18; f++)
        {
            uint16_t ref[49];
            memcpy(ref, g_pt[sf * 18 + f], sizeof ref);
            dmr_ep_voice_frame(ks, f, ref);
            if (memcmp(ref, g_ct[sf * 18 + f], sizeof ref) != 0) { bad++; }
        }
        CHECK(bad == 0, "TX ciphertext superframe %d: %d/18 frames differ from the EP reference", sf, bad);

        uint8_t frag[7][3];
        memset(frag, 0, sizeof frag);
        for (int n = 0; n < 18; n++)
        {
            const uint8_t *c = g_air[sf * 18 + n];
            frag[n / 3 + 1][n % 3] = (uint8_t)(((c[8] & 0x01) << 3) | ((c[8] & 0x10) ? 4 : 0) | ((c[7] & 0x01) << 1) | ((c[7] & 0x10) ? 1 : 0));
        }
        uint32_t le = 0;
        int ok = dmr_le_mi_decode(frag, &le);
        CHECK(ok && le == dmr_ep_mi_next(mi), "TX late entry sf%d: ok=%d got %08X want %08X", sf, ok, le, dmr_ep_mi_next(mi));
        if (sf < 3) { CHECK(le == FX_IV[sf], "TX late entry sf%d != the real radio's embedded IV %08X (got %08X)", sf, FX_IV[sf], le); }
        mi = dmr_ep_mi_next(mi);
    }
    /* the silence frame went out in the clear */
    CHECK(memcmp(g_ct[23], g_pt[23], sizeof g_pt[23]) == 0, "silence frame must stay clear on TX");
}

/* Feed the transmitted call to our own RX. withPi: PI-seeded; else LC-privacy + late-entry bootstrap. */
static int loopback(int withPi, int firstDecodedSf)
{
    int bad = 0;
    uint8_t pi7[7], pi[12];
    uint8_t lc[12] = { 0x00, 0x10, 0x40, 0, 0, 0xC8, 0, 0, 0, 0, 0, 0 };

    setKeys();
    dmrAesTxStart(EPSLOT, FX_PI_MI);                   /* only to get the PI bytes */
    dmrAesTxBuildPI(pi7);
    dmrAesInit(); dmrAesSetKeyRam(1, AESKEY1); dmrAesSetKeyRamEp(EPSLOT, FX_KEY);   /* fresh RX, TX state gone */
    s_keyHint = EPSLOT;
    if (withPi) { memcpy(pi, pi7, 7); memset(pi + 7, 0, 5); dmrAesRxPI(pi, 12); }
    else        { dmrAesRxPI(lc, 12); }

    for (int sf = 0; sf < NSF; sf++)
    {
        for (int seq = 1; seq <= 6; seq++)
        {
            uint8_t b27[27];
            for (int cw = 0; cw < 3; cw++) { memcpy(b27 + cw * 9, g_air[sf * 18 + (seq - 1) * 3 + cw], 9); }
            dmrAesRxBurst(seq);
            dmrAesRxLateEntry(seq, b27);
            for (int idx = 0; idx < 3; idx++)
            {
                int n = sf * 18 + (seq - 1) * 3 + idx;
                uint16_t b49[49];
                memcpy(b49, g_ct[n], sizeof b49);
                dmrAesRxCodecFrame(b49, idx);
                if (sf >= firstDecodedSf && memcmp(b49, g_pt[n], sizeof b49) != 0) { bad++; }
            }
        }
    }
    return bad;
}

int main(void)
{
    (void)FX_AIR;
    testAlgSelectionAndSignalling();
    testCiphertextAndLateEntry();
    int b1 = loopback(1, 0);
    CHECK(b1 == 0, "PI-seeded loopback: %d frames wrong", b1);
    int b2 = loopback(0, 2);        /* late-entry only: first superframe locks the MI, the next confirms */
    CHECK(b2 == 0, "late-entry-only loopback (from superframe 2): %d frames wrong", b2);
    printf("%s\n", fails ? "=== FAILURES ===" : "ALL PASS");
    return fails ? 1 : 0;
}

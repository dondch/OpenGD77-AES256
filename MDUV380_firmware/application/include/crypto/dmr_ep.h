/*
 * dmr_ep.h — Motorola/DMRA "Enhanced Privacy" (RC4, PI-header ALG ID 0x21) voice crypto.
 *
 * Self-contained cipher core, deliberately independent of the AES-256 path (dmr_aes.c); the
 * only link between them is the shared AMBE silence-vector helper. Not yet wired into the
 * HR-C6000 / codec hooks.
 *
 * Scheme (from DSD-FME behaviour as documented publicly, cross-checked on an on-air capture):
 *   - RC4 key  = key[5] || MI[4] (MI big-endian); the first 256 keystream bytes are discarded.
 *   - every 49-bit AMBE frame consumes 7 keystream bytes (56 bits: 49 applied MSB-first, 7
 *     skipped), contiguous across the 18 frames of a superframe => 126 bytes per superframe.
 *   - the AMBE silence vector is sent in the clear but still consumes its 7-byte slot.
 *   - the 32-bit MI advances once per superframe through the LFSR x^32+x^4+x^2+1 (32 shifts).
 *   - the late-entry IV carried in the AMBE C3 bits (same Golay(24,12)+CRC4 carrier as the
 *     AES scheme) names the NEXT superframe's MI.
 *
 * LEGAL: encrypted voice is illegal on amateur bands in most jurisdictions. Commercial/PMR only.
 */
#ifndef DMR_EP_H
#define DMR_EP_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DMR_EP_KEY_BYTES        5     /* 40-bit Enhanced Privacy key */
#define DMR_EP_ALG_ID           0x21  /* PI-header ALG ID (RC4), FID 0x10 */
#define DMR_EP_WARMUP_BYTES     256
#define DMR_EP_FRAME_KS_BYTES   7     /* keystream bytes consumed per 49-bit AMBE frame */
#define DMR_EP_FRAMES_PER_SF    18
#define DMR_EP_SF_KS_BYTES      (DMR_EP_FRAME_KS_BYTES * DMR_EP_FRAMES_PER_SF)   /* 126 */

/* Plain RC4 (exposed for unit tests; variable key length 1..256). */
typedef struct { uint8_t s[256]; uint8_t i, j; } dmr_rc4_t;
void dmr_rc4_init(dmr_rc4_t *c, const uint8_t *key, size_t keylen);
void dmr_rc4_bytes(dmr_rc4_t *c, uint8_t *out, size_t n);
void dmr_rc4_skip(dmr_rc4_t *c, size_t n);

/* MI schedule. next = one superframe forward; prev is its exact inverse (late-entry rewind). */
uint32_t dmr_ep_mi_next(uint32_t mi);
uint32_t dmr_ep_mi_prev(uint32_t mi);

/* Keystream for one superframe: RC4(key||MI), 256 bytes discarded, then 126 bytes. */
void dmr_ep_superframe_keystream(const uint8_t key[DMR_EP_KEY_BYTES], uint32_t mi,
                                 uint8_t ks[DMR_EP_SF_KS_BYTES]);

/* En/decrypt one 49-bit AMBE frame in place (XOR: same operation both directions).
 * b49[0..48], one bit per entry (bit 0 used), the same layout dmr_aes_voice_frame uses.
 * frame_idx = 0..17 within the superframe. A frame that IS the AMBE silence vector is left
 * untouched (sent in clear, slot still consumed). Returns 1 if it was XORed, 0 if skipped. */
int dmr_ep_voice_frame(const uint8_t ks[DMR_EP_SF_KS_BYTES], int frame_idx, uint16_t *b49);

#ifdef __cplusplus
}
#endif
#endif /* DMR_EP_H */

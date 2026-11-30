/* dmr_ep.c — Motorola/DMRA Enhanced Privacy (RC4) voice crypto core. See dmr_ep.h. */
#include "crypto/dmr_ep.h"
#include "crypto/dmr_aes.h"   /* dmr_ambe_is_silence() */

void dmr_rc4_init(dmr_rc4_t *c, const uint8_t *key, size_t keylen)
{
    uint8_t j = 0;
    for (int i = 0; i < 256; i++) { c->s[i] = (uint8_t)i; }
    for (int i = 0; i < 256; i++)
    {
        j = (uint8_t)(j + c->s[i] + key[(size_t)i % keylen]);
        uint8_t t = c->s[i]; c->s[i] = c->s[j]; c->s[j] = t;
    }
    c->i = 0;
    c->j = 0;
}

void dmr_rc4_bytes(dmr_rc4_t *c, uint8_t *out, size_t n)
{
    uint8_t i = c->i, j = c->j;
    for (size_t k = 0; k < n; k++)
    {
        i = (uint8_t)(i + 1);
        j = (uint8_t)(j + c->s[i]);
        uint8_t t = c->s[i]; c->s[i] = c->s[j]; c->s[j] = t;
        out[k] = c->s[(uint8_t)(c->s[i] + c->s[j])];
    }
    c->i = i;
    c->j = j;
}

void dmr_rc4_skip(dmr_rc4_t *c, size_t n)
{
    uint8_t i = c->i, j = c->j;
    for (size_t k = 0; k < n; k++)
    {
        i = (uint8_t)(i + 1);
        j = (uint8_t)(j + c->s[i]);
        uint8_t t = c->s[i]; c->s[i] = c->s[j]; c->s[j] = t;
    }
    c->i = i;
    c->j = j;
}

/* x^32 + x^4 + x^2 + 1: shift left, feedback = b31 ^ b3 ^ b1, 32 shifts per superframe. */
uint32_t dmr_ep_mi_next(uint32_t mi)
{
    for (int k = 0; k < 32; k++)
    {
        uint32_t fb = ((mi >> 31) ^ (mi >> 3) ^ (mi >> 1)) & 1u;
        mi = (mi << 1) | fb;
    }
    return mi;
}

/* Exact inverse of one shift: the shifted-in bit was b31^b3^b1 of the OLD word, whose b3 and
 * b1 are b4 and b2 of the new word, so the old b31 is recoverable. */
uint32_t dmr_ep_mi_prev(uint32_t mi)
{
    for (int k = 0; k < 32; k++)
    {
        uint32_t fb  = mi & 1u;
        uint32_t b31 = fb ^ ((mi >> 4) & 1u) ^ ((mi >> 2) & 1u);
        mi = (mi >> 1) | (b31 << 31);
    }
    return mi;
}

void dmr_ep_superframe_keystream(const uint8_t key[DMR_EP_KEY_BYTES], uint32_t mi,
                                 uint8_t ks[DMR_EP_SF_KS_BYTES])
{
    uint8_t k9[DMR_EP_KEY_BYTES + 4];
    dmr_rc4_t c;
    for (int i = 0; i < DMR_EP_KEY_BYTES; i++) { k9[i] = key[i]; }
    k9[DMR_EP_KEY_BYTES + 0] = (uint8_t)(mi >> 24);
    k9[DMR_EP_KEY_BYTES + 1] = (uint8_t)(mi >> 16);
    k9[DMR_EP_KEY_BYTES + 2] = (uint8_t)(mi >> 8);
    k9[DMR_EP_KEY_BYTES + 3] = (uint8_t)(mi);
    dmr_rc4_init(&c, k9, sizeof k9);
    dmr_rc4_skip(&c, DMR_EP_WARMUP_BYTES);
    dmr_rc4_bytes(&c, ks, DMR_EP_SF_KS_BYTES);
    for (size_t i = 0; i < sizeof c; i++) { ((volatile uint8_t *)&c)[i] = 0; }   /* wipe RC4 state */
}

int dmr_ep_voice_frame(const uint8_t ks[DMR_EP_SF_KS_BYTES], int frame_idx, uint16_t *b49)
{
    if (frame_idx < 0 || frame_idx >= DMR_EP_FRAMES_PER_SF) { return 0; }
    if (dmr_ambe_is_silence(b49)) { return 0; }
    const uint8_t *k = ks + frame_idx * DMR_EP_FRAME_KS_BYTES;
    for (int i = 0; i < 49; i++)
    {
        b49[i] ^= (uint16_t)((k[i >> 3] >> (7 - (i & 7))) & 1u);
    }
    return 1;
}

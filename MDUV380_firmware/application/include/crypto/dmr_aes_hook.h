/* Glue between OpenGD77 HR-C6000 DMR path and the DMRA AES-256 module.
 * Always compiled in; the RX/TX hooks are no-ops until an encrypted call is active. */
#ifndef DMR_AES_HOOK_H
#define DMR_AES_HOOK_H
#include <stdint.h>
/* First SPI-flash byte of the key table's used entries (keyId 1). It lies inside OpenGD77's
 * second DMR-ID storage area (0xD8000 up), so the ID database must end here. */
#define DMR_AES_KEY_TABLE_FLASH_START 0xDA000u
void dmrAesInit(void);   /* zero AES state at boot (.ccmram is not startup-initialized) */
void dmrAesSetKeyRam(uint8_t keyId, const uint8_t *key32); /* RAM-only key load (bench) */
void dmrAesLoadKeys(void);
int  dmrAesStoreKey(uint8_t keyId, const uint8_t *key32);
/* TX key selection: 0 = encrypted TX disabled, otherwise the keyId to transmit with. */
uint8_t dmrAesTxKeyId(void);
int     dmrAesSetTxKeyId(uint8_t keyId);
/* On-radio key management (UI/main-loop context only — these do SPI-flash writes
 * that use osDelay, so they must NOT run from the CPS critical section). */
int      dmrAesEnsureCustomDataRegion(void); /* write the "OpenGD77" magic on a blank custom-data region */
int      dmrAesClearKey(uint8_t keyId);      /* clear the stored key for keyId */
void dmrAesEraseCustomSectorKeepTxKey(void); /* erase the first custom-data sector but keep the TX selector */
/* Check values of slot keyId, never key bytes: [0]=1 when flash holds a key, [1..2]=its CRC-32 low
 * 16 bits (big-endian), [3..5]=the same for the RAM copy in use, [6]=0. The reply of CPS 0x8D, in
 * the format OpenTYT's tools read. */
void     dmrAesKeyCheck(uint8_t keyId, uint8_t out[7]);
uint16_t dmrAesGetKeyMask(void);             /* bit k set => keyId k (1..15) has a stored key */
/* RX. Decryption is applied in the codec at the 49-bit decoded-AMBE layer
 * (dmrAesRxCodecFrame), NOT on the 27 raw FEC octets. The HR-C6000 ISR calls
 * dmrAesRxBurst(seq) per voice burst to advance the superframe/keystream offset;
 * codecDecode calls dmrAesRxCodecFrame per decoded AMBE frame. */
void dmrAesRxPI(const uint8_t *pi, int len);
void dmrAesRxBurst(int seq);                       /* per voice burst (seq 1..6) */
void dmrAesRxLateEntry(int seq, const uint8_t *ambe27); /* read Late-Entry MI bits from a burst */
uint8_t dmrAesRxKeyHint(void);  /* key id to try first on a late-entry bootstrap (the current channel's
                                 * key, else the global TX key), 0 = none; defined in HR-C6000.c, weak
                                 * default in the hook returns 0 */
void dmrAesRxEmbSb(const uint8_t sb4[4], uint8_t src); /* burst-F EMB Late Entry Single Block as received
                                                         * (page 0x02 regs 0x29..0x2C): the announced alg + key
                                                         * id, tried first by the late-entry bootstrap */
int  dmrAesRxWantEmbSb(void);                      /* 1 while the block is still worth reading for this stream */
void dmrAesRxCodecFrame(uint16_t *b49, int idxInBurst); /* per decoded AMBE frame (idx 0..2) */
void dmrAesRxEnd(void);
#define DMR_AES_RX_NO_CALL     (-1)   /* no voice LC or key yet: nothing known about a call */
#define DMR_AES_RX_KEY_UNKNOWN 0xFF   /* the call is encrypted and we are not decrypting it */
int  dmrAesRxCallKey(void);   /* 0 = clear call, 1..15 = key slot decrypting it, or one of the above */
/* TX */
void dmrAesTxStart(uint8_t keyId, uint32_t miSeed);
int  dmrAesTxBuildPI(uint8_t *piOut7);
void dmrAesTxVoice(uint8_t *ambe, int seq);
void dmrAesTxCodecFrame(uint16_t *b49);            /* encrypt 49 AMBE params during encode */
void dmrAesTxStuffMI(uint16_t *b72);               /* stuff Late-Entry MI into post-ECC codeword */
int  dmrAesTxActive(void);
void dmrAesTxEnd(void);
int  dmrAesTxEmbSb(uint8_t out4[4]);               /* burst-F EMB Late-Entry Single Block (alg/key) */
#ifdef DMR_AES_DIAG_PATTERN
int  dmrAesDiagPattern(uint16_t *b49);             /* DIAGNOSTIC: inject known params, returns 1 */
#endif
#ifdef DMR_AES_DIAG_ENCPAT
int  dmrAesDiagConstPattern(uint16_t *b49);        /* DIAGNOSTIC: constant known plaintext (then encrypted) */
#endif
#ifdef DMR_AES_DIAG_RX
void dmrAesDiagRxMark(uint8_t type);               /* DIAGNOSTIC: log an RX event (3=LCRESET 4=RXEND) */
void dmrAesDiagLateEntry(uint8_t slotState, uint8_t gatePassed); /* DIAGNOSTIC: chip late-entry int (reg0x82 b4) fired */
void dmrAesDiagSyncClass0(uint8_t reg51);          /* DIAGNOSTIC: received-data int with reg 0x51 SyncClass 0 */
void dmrAesResetRxDiag(void);                      /* DIAGNOSTIC: clear the RX event ring */
int  dmrAesGetRxDiag(uint8_t *out, int max);       /* DIAGNOSTIC: snapshot the RX event ring */
void dmrAesDiagCapArm(void);                       /* DIAGNOSTIC: arm one-superframe raw-burst capture */
int  dmrAesGetCapData(uint8_t *out, int max);      /* DIAGNOSTIC: dump the captured raw bursts */
#endif
#endif

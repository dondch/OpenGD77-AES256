/* Host test: the ways the key store could make a selected key vanish and a call go out in clear.
 *  - reloading the store (a key written over USB) while the timeslot ISR starts a call;
 *  - the boot shortcut that erases the custom-data sector holding the global TX-key selector.
 * SPI_Flash_read stands in for the ISR: it can start a call at every flash access of a reload.
 *
 * Build: gcc -O2 -Itests/stubs -Iapplication/include -o /tmp/test_key_reload \
 *          tests/test_key_reload.c application/source/crypto/dmr_aes_hook.c \
 *          application/source/crypto/dmr_aes.c && /tmp/test_key_reload
 */
#include <stdio.h>
#include <string.h>
#include "crypto/dmr_aes.h"
#include "crypto/dmr_aes_hook.h"
#include "functions/codeplug.h"
#include "functions/ticks.h"
#include "hardware/SPI_Flash.h"

static uint8_t flash[0x100000];
static uint8_t selector[2048];
static int selectorLen, isrOn, isrStarts, isrClear;

static void isr(void)
{
    if (!isrOn) { return; }
    isrStarts++;
    uint8_t id = dmrAesTxKeyId();
    dmrAesTxStart(id, 0x12345678u);
    if ((id != 1) || !dmrAesTxActive()) { isrClear++; }
}
bool SPI_Flash_read(uint32_t a, uint8_t *b, int n) { isr(); memcpy(b, flash + a, (size_t)n); isr(); return true; }
bool SPI_Flash_write(uint32_t a, uint8_t *b, int n) { memcpy(flash + a, b, (size_t)n); return true; }
bool SPI_Flash_eraseSector(uint32_t a) { memset(flash + a, 0xFF, 4096); selectorLen = 0; return true; }
bool codeplugGetOpenGD77CustomDataBounded(CodeplugCustomDataType_t t, uint8_t *b, int n)
{
    (void)t; isr();
    if (selectorLen == 0) { return false; }
    memcpy(b, selector, (size_t)((n < selectorLen) ? n : selectorLen)); isr();
    return true;
}
bool codeplugSetOpenGD77CustomData(CodeplugCustomDataType_t t, uint8_t *b, int n)
{
    (void)t;
    if (memcmp(flash + FLASH_ADDRESS_OFFSET, "OpenGD77", 8) != 0) { return false; }
    memcpy(selector, b, (size_t)n); selectorLen = n; return true;
}
uint32_t ticksGetMillis(void) { return 0; }

static int fails;
static void check(int ok, const char *what) { printf("  %s %s\n", ok ? "PASS" : "FAIL", what); fails += !ok; }

int main(void)
{
    uint8_t k1[32], k2[32];
    for (int i = 0; i < 32; i++) { k1[i] = (uint8_t)(i + 1); k2[i] = (uint8_t)(200 - i); }
    memset(flash, 0xFF, sizeof flash);
    dmrAesInit();
    check(dmrAesEnsureCustomDataRegion() && dmrAesStoreKey(1, k1) && dmrAesSetTxKeyId(1), "key 1 stored and selected");

    isrOn = 1; dmrAesStoreKey(2, k2); isrOn = 0;
    check((isrStarts > 0) && (isrClear == 0), "a call started at any point of a key reload is encrypted with key 1");
    check((dmr_aes_key_ptr(2) != NULL) && (memcmp(dmr_aes_key_ptr(2), k2, 32) == 0), "the new key is loaded");

    dmrAesClearKey(2);
    check(dmr_aes_key_ptr(2) == NULL, "a deleted key leaves the RAM store");
    dmrAesSetKeyRam(0, k2); dmrAesLoadKeys();
    check(dmr_aes_key_ptr(0) == NULL, "a reload drops slot 0");

    dmrAesEraseCustomSectorKeepTxKey();
    check((selectorLen != 0) && (dmrAesTxKeyId() == 1), "the boot erase keeps the selected TX key");
    dmrAesSetTxKeyId(0); dmrAesEraseCustomSectorKeepTxKey();
    check((selectorLen == 0) && (dmrAesTxKeyId() == 0), "with no key selected the sector is left blank");
    printf("%s\n", fails ? "FAILED" : "ALL PASS");
    return fails ? 1 : 0;
}

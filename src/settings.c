#include "settings.h"
#include "stm32f7xx_hal.h"
#include "iq.h"
#include "ui.h"
#include "ssb_rx.h"
#include "ssb_tx.h"
#include "spectrum.h"
#include "utils.h"
#include <stddef.h>
#include <string.h>

#define SECTOR      FLASH_SECTOR_7
#define SECTOR_BASE 0x08060000u
#define SECTOR_SIZE 0x20000u
#define MAGIC       0x53445231u // "SDR1": change when the record layout changes
#define ERASED      0xFFFFFFFFu
#define BOOT_ERASE_SLACK 256    // records left free at boot below which the sector is erased

typedef struct {
    uint32_t magic;
    uint32_t freq;
    uint16_t volume;
    uint8_t mic_gain, mode, tx_lsb, span, step;
    uint8_t check; // XOR of the bytes above
} record_t;

_Static_assert(sizeof(record_t) == 16, "record_t must be 4 words");
#define N_RECORDS (SECTOR_SIZE / sizeof(record_t))

static const record_t *const slots = (const record_t *)SECTOR_BASE;
static record_t saved;    // what flash holds now
static int next_slot;     // first erased slot, N_RECORDS = full
static int enabled;       // 0 if the firmware reaches into the sector
static uint32_t changed_ms;

static uint8_t checksum(const record_t *r) {
    const uint8_t *b = (const uint8_t *)r;
    uint8_t x = 0x5A;
    for (unsigned i = 0; i < offsetof(record_t, check); i++) x ^= b[i];
    return x;
}

static void capture(record_t *r) {
    memset(r, 0, sizeof(*r));
    r->magic = MAGIC;
    r->freq = iq_get_frequency();
    r->volume = ssb_rx_get_volume();
    r->mic_gain = ssb_tx_get_gain();
    r->mode = iq_get_sideband();
    r->tx_lsb = ssb_tx_get_lsb();
    r->span = spectrum_get_span();
    r->step = (uint8_t)ui_get_step();
    r->check = checksum(r);
}

static int slot_erased(int i) {
    const uint32_t *w = (const uint32_t *)&slots[i];
    return w[0] == ERASED && w[1] == ERASED && w[2] == ERASED && w[3] == ERASED;
}

static int slot_valid(int i) {
    return slots[i].magic == MAGIC && slots[i].check == checksum(&slots[i]);
}

static int program(int i, const record_t *r) {
    const uint32_t *w = (const uint32_t *)r;
    uint32_t addr = SECTOR_BASE + (uint32_t)i * sizeof(record_t);
    int ok = 1;
    HAL_FLASH_Unlock();
    for (int k = 0; k < 4 && ok; k++) {
        ok = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, addr + 4u * k, w[k]) == HAL_OK;
    }
    HAL_FLASH_Lock();
    return ok;
}

static int erase(void) {
    FLASH_EraseInitTypeDef e = {
        .TypeErase = FLASH_TYPEERASE_SECTORS, .Sector = SECTOR, .NbSectors = 1, .VoltageRange = FLASH_VOLTAGE_RANGE_3};
    uint32_t bad;
    HAL_FLASH_Unlock();
    int ok = HAL_FLASHEx_Erase(&e, &bad) == HAL_OK;
    HAL_FLASH_Lock();
    return ok;
}

void settings_load(void) {
    extern uint32_t _sidata, _sdata, _edata; // the firmware image ends with the .data initial values
    uint32_t image_end = (uint32_t)&_sidata + ((uint32_t)&_edata - (uint32_t)&_sdata);
    enabled = image_end <= SECTOR_BASE;
    if (!enabled) return;

    // The newest record is the last valid one before the first erased slot
    int last = -1;
    next_slot = 0;
    while (next_slot < (int)N_RECORDS && !slot_erased(next_slot)) {
        if (slot_valid(next_slot)) last = next_slot;
        next_slot++;
    }

    if (last >= 0) {
        const record_t *r = &slots[last];
        iq_set_frequency(r->freq);
        ssb_rx_set_volume(r->volume);
        ssb_tx_set_gain(r->mic_gain);
        iq_set_sideband(r->tx_lsb ? SIDEBAND_LSB : SIDEBAND_USB); // the transmitter's sideband, then the mode
        iq_set_sideband(r->mode);
        spectrum_set_span(r->span);
        ui_set_step(r->step);
    }
    capture(&saved); // as applied (clamped), also when nothing was saved yet

    if (next_slot > (int)N_RECORDS - BOOT_ERASE_SLACK && erase()) {
        next_slot = 0;
        if (last >= 0 && program(0, &saved)) next_slot = 1;
    }
}

void settings_poll(void) {
    static record_t last_seen;
    static uint32_t checked_ms;
    uint32_t now = get_ticks_ms();
    if (!enabled || now - checked_ms < 100) return;
    checked_ms = now;

    record_t cur;
    capture(&cur);
    if (memcmp(&cur, &last_seen, sizeof(cur)) != 0) {
        last_seen = cur; // restart the delay on every change: a spinning encoder saves once, after it stops
        changed_ms = now;
        return;
    }
    if (memcmp(&cur, &saved, sizeof(cur)) != 0 && now - changed_ms >= SETTINGS_SAVE_DELAY_MS &&
        next_slot < (int)N_RECORDS) {
        program(next_slot++, &cur); // a failed slot is skipped on load (its check byte won't match)
        saved = cur;                // and not retried until the next change
    }
}

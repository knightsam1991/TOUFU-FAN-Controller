/* SPDX-License-Identifier: MIT */
#include "rom_id.h"

#ifndef ROM_ID_USE_FLASH_SAFE_EXECUTE
#define ROM_ID_USE_FLASH_SAFE_EXECUTE 0
#endif

#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "pico/rand.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#if ROM_ID_USE_FLASH_SAFE_EXECUTE
#include "pico/flash.h"
#endif

#include <string.h>

#define ROM_ID_MAGIC     0x54464349u              /* "TFCI" */
#define ROM_ID_OFFSET    (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)
#define ROM_ID_PAGE_SIZE FLASH_PAGE_SIZE

typedef struct {
    uint32_t magic;
    uint32_t checksum;
    uint8_t  id[8];
    uint8_t  rsv[4];
} rom_id_record_t;

_Static_assert(sizeof(rom_id_record_t) <= ROM_ID_PAGE_SIZE,
               "rom id record must fit in one flash page");

static uint8_t s_id[8];
static uint8_t s_page[ROM_ID_PAGE_SIZE];

/* 全 0 / 全 FF 都不是有效 ID：RP2354A/B 未烧录 OTP 时就是这两种值。 */
static bool id_valid(const uint8_t id[8])
{
    bool all_zero = true;
    bool all_ones = true;
    for (int i = 0; i < 8; i++) {
        if (id[i] != 0x00) all_zero = false;
        if (id[i] != 0xFF) all_ones = false;
    }
    return !all_zero && !all_ones;
}

static uint32_t id_checksum(const uint8_t id[8])
{
    uint32_t s = ROM_ID_MAGIC;
    for (int i = 0; i < 8; i++) s += (uint32_t)id[i] * (uint32_t)(i + 1);
    return s ^ 0xA5A5A5A5u;
}

static bool record_read(rom_id_record_t *rec)
{
    memcpy(rec, (const void *)(XIP_BASE + ROM_ID_OFFSET), sizeof(*rec));
    return rec->magic == ROM_ID_MAGIC &&
           rec->checksum == id_checksum(rec->id) &&
           id_valid(rec->id);
}

#if ROM_ID_USE_FLASH_SAFE_EXECUTE
/* 双核版里 core1 已登记为 flash_safe_execute 的受害者，擦写都要走安全区。 */
static void erase_cb(void *arg)   { (void)arg; flash_range_erase(ROM_ID_OFFSET, FLASH_SECTOR_SIZE); }
static void program_cb(void *arg) { (void)arg; flash_range_program(ROM_ID_OFFSET, s_page, ROM_ID_PAGE_SIZE); }
#endif

static bool record_write(const uint8_t id[8])
{
    rom_id_record_t rec;
    memset(&rec, 0, sizeof(rec));
    rec.magic    = ROM_ID_MAGIC;
    rec.checksum = id_checksum(id);
    memcpy(rec.id, id, sizeof(rec.id));

    memset(s_page, 0xFF, sizeof(s_page));
    memcpy(s_page, &rec, sizeof(rec));

#if ROM_ID_USE_FLASH_SAFE_EXECUTE
    if (flash_safe_execute(erase_cb, NULL, 100u) != 0) return false;
    if (flash_safe_execute(program_cb, NULL, 100u) != 0) return false;
#else
    /* 单核：关中断即可，调用点都在 core1 启动前。 */
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(ROM_ID_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(ROM_ID_OFFSET, s_page, ROM_ID_PAGE_SIZE);
    restore_interrupts(irq);
#endif

    rom_id_record_t verify;
    return record_read(&verify) && memcmp(verify.id, id, 8) == 0;
}

void rom_id_init(void)
{
    pico_unique_board_id_t chip_id;
    pico_get_unique_board_id(&chip_id);
    if (id_valid(chip_id.id)) {
        memcpy(s_id, chip_id.id, sizeof(s_id));
        return;
    }

    rom_id_record_t rec;
    if (record_read(&rec)) {
        memcpy(s_id, rec.id, sizeof(s_id));
        return;
    }

    /* 现生成并固化：TRNG 来自芯片硬件，两块板撞 ID 的概率可忽略。 */
    uint8_t fresh[8];
    do {
        uint32_t a = get_rand_32();
        uint32_t b = get_rand_32();
        memcpy(fresh,     &a, 4);
        memcpy(fresh + 4, &b, 4);
    } while (!id_valid(fresh));

    if (record_write(fresh)) {
        memcpy(s_id, fresh, sizeof(s_id));
        return;
    }

    flash_get_unique_id(s_id);
    if (!id_valid(s_id)) memset(s_id, 0, sizeof(s_id));
}

const uint8_t *rom_id_bytes(void)
{
    return s_id;
}

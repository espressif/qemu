/*
 * QTest verifying that ESP flash cache/MMU controllers drain in-flight m25p80
 * async writes before reading flash pages from the shared BlockBackend.
 *
 * Attaching a write-throttled MTD drive (throttling.iops-write=1) under
 * -accel qtest keeps queued blk_aio_pwritev() requests in flight until the
 * BlockBackend is drained or virtual time advances. Mapping an MMU page while
 * writes or erases are still in flight therefore reads stale backing-file
 * bytes unless the cache/MMU model calls blk_drain() before blk_pread().
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/units.h"
#include "hw/misc/esp32_reg.h"
#include "hw/misc/esp32_dport.h"
#include "hw/ssi/esp32_spi.h"
#include "hw/ssi/esp32c3_spi.h"
#include "esp-qtest.h"

#include <glib/gstdio.h>

#define FLASH_IMAGE_SIZE        (4 * MiB)
#define TEST_PHYS_PAGE          1U
#define TEST_WORD_PAGE0         0x13579BDFU
#define TEST_WORD_PAGE1         0x2468ACE0U
#define TEST_WORD_QUOTA         0x11223344U
#define M25P80_PAGE_SIZE        256U

#define SPI_MEM_MMU_ITEM_CONTENT_OFF    0x37C
#define SPI_MEM_MMU_ITEM_INDEX_OFF      0x380

typedef enum {
    SPI_KIND_ESP32,
    SPI_KIND_SPI_MEM,
} EspSpiKind;

typedef enum {
    MMU_KIND_DPORT,
    MMU_KIND_TABLE,
    MMU_KIND_INDEXED,
} EspMmuKind;

typedef struct {
    const char *machine;
    EspSpiKind spi_kind;
    uint32_t spi1_base;
    EspMmuKind mmu_kind;
    uint32_t mmu_base;
    uint32_t mmu_valid_or_invalid_mask;
    uint32_t flash_win_base;
    uint32_t page_size;
} FlashCacheSpec;

static const FlashCacheSpec flash_cache_specs[] = {
    {
        .machine = "esp32",
        .spi_kind = SPI_KIND_ESP32,
        .spi1_base = 0x3FF42000,
        .mmu_kind = MMU_KIND_DPORT,
        .mmu_base = 0x3FF00000,
        .mmu_valid_or_invalid_mask = ESP32_CACHE_MMU_INVALID_VAL,
        .flash_win_base = 0x3F400000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32s3",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x60002000,
        .mmu_kind = MMU_KIND_TABLE,
        .mmu_base = 0x600C5000,
        .mmu_valid_or_invalid_mask = (1U << 14),
        .flash_win_base = 0x3C000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32c3",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x60002000,
        .mmu_kind = MMU_KIND_TABLE,
        .mmu_base = 0x600C5000,
        .mmu_valid_or_invalid_mask = (1U << 8),
        .flash_win_base = 0x3C000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32c6",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x60003000,
        .mmu_kind = MMU_KIND_INDEXED,
        .mmu_base = 0x60002000,
        .mmu_valid_or_invalid_mask = (1U << 9),
        .flash_win_base = 0x42000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32h2",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x60003000,
        .mmu_kind = MMU_KIND_INDEXED,
        .mmu_base = 0x60002000,
        .mmu_valid_or_invalid_mask = (1U << 9),
        .flash_win_base = 0x42000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32c5",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x60003000,
        .mmu_kind = MMU_KIND_INDEXED,
        .mmu_base = 0x60002000,
        .mmu_valid_or_invalid_mask = (1U << 10),
        .flash_win_base = 0x42000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32c61",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x60003000,
        .mmu_kind = MMU_KIND_INDEXED,
        .mmu_base = 0x60002000,
        .mmu_valid_or_invalid_mask = (1U << 10),
        .flash_win_base = 0x42000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32h4",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x60099000,
        .mmu_kind = MMU_KIND_INDEXED,
        .mmu_base = 0x60098000,
        .mmu_valid_or_invalid_mask = (1U << 10),
        .flash_win_base = 0x42000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32p4",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x5008D000,
        .mmu_kind = MMU_KIND_INDEXED,
        .mmu_base = 0x5008C000,
        .mmu_valid_or_invalid_mask = (1U << 12),
        .flash_win_base = 0x40000000,
        .page_size = 64 * KiB,
    },
    {
        .machine = "esp32s31",
        .spi_kind = SPI_KIND_SPI_MEM,
        .spi1_base = 0x20501000,
        .mmu_kind = MMU_KIND_INDEXED,
        .mmu_base = 0x20500000,
        .mmu_valid_or_invalid_mask = (1U << 12),
        .flash_win_base = 0x40000000,
        .page_size = 256 * KiB,
    },
};

static const FlashCacheSpec *find_spec(const char *machine)
{
    for (size_t i = 0; i < ARRAY_SIZE(flash_cache_specs); i++) {
        if (g_str_equal(flash_cache_specs[i].machine, machine)) {
            return &flash_cache_specs[i];
        }
    }
    return NULL;
}

static void spi1_program_word(QTestState *qts, const FlashCacheSpec *spec,
                              uint32_t addr, uint32_t word)
{
    uint32_t base = spec->spi1_base;

    if (spec->spi_kind == SPI_KIND_ESP32) {
        esp_reg_writel(qts, base, A_SPI_USER1,
                       FIELD_DP32(0, SPI_USER1, ADDR_BITLEN, 23));
        esp_reg_writel(qts, base, A_SPI_CMD, R_SPI_CMD_WREN_MASK);
        esp_reg_writel(qts, base, A_SPI_ADDR, (4U << 24) | (addr & 0xFFFFFFU));
        esp_reg_writel(qts, base, A_SPI_W0, word);
        esp_reg_writel(qts, base, A_SPI_CMD, R_SPI_CMD_PP_MASK);
    } else {
        esp_reg_writel(qts, base, A_SPI_MEM_USER1,
                       FIELD_DP32(0, SPI_MEM_USER1, USR_ADDR_BITLEN, 23));
        esp_reg_writel(qts, base, A_SPI_MEM_CMD,
                       R_SPI_MEM_CMD_FLASH_WREN_MASK);
        esp_reg_writel(qts, base, A_SPI_MEM_ADDR,
                       (4U << 24) | (addr & 0xFFFFFFU));
        esp_reg_writel(qts, base, A_SPI_MEM_W0, word);
        esp_reg_writel(qts, base, A_SPI_MEM_CMD, R_SPI_MEM_CMD_FLASH_PP_MASK);
    }
}

static void spi1_erase_sector(QTestState *qts, const FlashCacheSpec *spec,
                              uint32_t addr)
{
    uint32_t base = spec->spi1_base;

    if (spec->spi_kind == SPI_KIND_ESP32) {
        esp_reg_writel(qts, base, A_SPI_USER1,
                       FIELD_DP32(0, SPI_USER1, ADDR_BITLEN, 23));
        esp_reg_writel(qts, base, A_SPI_CMD, R_SPI_CMD_WREN_MASK);
        esp_reg_writel(qts, base, A_SPI_ADDR, addr & 0xFFFFFFU);
        esp_reg_writel(qts, base, A_SPI_CMD, R_SPI_CMD_SE_MASK);
    } else {
        esp_reg_writel(qts, base, A_SPI_MEM_USER1,
                       FIELD_DP32(0, SPI_MEM_USER1, USR_ADDR_BITLEN, 23));
        esp_reg_writel(qts, base, A_SPI_MEM_CMD,
                       R_SPI_MEM_CMD_FLASH_WREN_MASK);
        esp_reg_writel(qts, base, A_SPI_MEM_ADDR, addr & 0xFFFFFFU);
        esp_reg_writel(qts, base, A_SPI_MEM_CMD, R_SPI_MEM_CMD_FLASH_SE_MASK);
    }
}

static void mmu_map_slot0(QTestState *qts, const FlashCacheSpec *spec,
                          uint32_t phys_page)
{
    switch (spec->mmu_kind) {
    case MMU_KIND_DPORT:
        qtest_writel(qts, spec->mmu_base + 0x10000, phys_page);
        esp_reg_writel(qts, spec->mmu_base, A_DPORT_PRO_CACHE_CTRL1, 0);
        esp_reg_writel(qts, spec->mmu_base, A_DPORT_PRO_CACHE_CTRL,
                       R_DPORT_PRO_CACHE_CTRL_CACHE_ENA_MASK |
                       R_DPORT_PRO_CACHE_CTRL_CACHE_FLUSH_ENA_MASK);
        break;
    case MMU_KIND_TABLE:
        /* Toggle through invalid so remapping the same page reloads flash. */
        qtest_writel(qts, spec->mmu_base, spec->mmu_valid_or_invalid_mask);
        qtest_writel(qts, spec->mmu_base, phys_page);
        break;
    case MMU_KIND_INDEXED:
        esp_reg_writel(qts, spec->mmu_base, SPI_MEM_MMU_ITEM_INDEX_OFF, 0);
        esp_reg_writel(qts, spec->mmu_base, SPI_MEM_MMU_ITEM_CONTENT_OFF,
                       spec->mmu_valid_or_invalid_mask | phys_page);
        break;
    }
}

static QTestState *start_throttled_machine(const char *machine)
{
    g_autofree uint8_t *image = g_malloc(FLASH_IMAGE_SIZE);
    g_autofree char *path = NULL;
    g_autoptr(GError) err = NULL;
    QTestState *qts;
    int fd;

    memset(image, 0xFF, FLASH_IMAGE_SIZE);

    fd = g_file_open_tmp("esp-flash-cache-sync-XXXXXX.bin", &path, &err);
    g_assert_no_error(err);
    g_assert_cmpint(qemu_write_full(fd, image, FLASH_IMAGE_SIZE), ==,
                    FLASH_IMAGE_SIZE);
    close(fd);

    qts = qtest_initf(
        "-machine %s "
        "-drive file=%s,if=mtd,format=raw,throttling.iops-write=1",
        machine, path);
    g_unlink(path);
    return qts;
}

static void test_flash_cache_drains_inflight_writes(const void *data)
{
    const FlashCacheSpec *spec = data;
    const uint32_t phys_off = TEST_PHYS_PAGE * spec->page_size;
    QTestState *qts = start_throttled_machine(spec->machine);

    /* Consume the single write IOPS token so subsequent writes stay queued. */
    spi1_program_word(qts, spec, 0x0, TEST_WORD_QUOTA);

    /* Queue two m25p80 page writes across a 256-byte page boundary. */
    spi1_program_word(qts, spec, phys_off, TEST_WORD_PAGE0);
    spi1_program_word(qts, spec, phys_off + M25P80_PAGE_SIZE, TEST_WORD_PAGE1);

    /* Map the flash page immediately; blk_drain() must flush both writes. */
    mmu_map_slot0(qts, spec, TEST_PHYS_PAGE);
    g_assert_cmphex(qtest_readl(qts, spec->flash_win_base), ==,
                    TEST_WORD_PAGE0);
    g_assert_cmphex(qtest_readl(qts, spec->flash_win_base + M25P80_PAGE_SIZE),
                    ==, TEST_WORD_PAGE1);

    /* Queue a 4 KiB sector erase behind a quota-consuming write, then remap. */
    spi1_program_word(qts, spec, M25P80_PAGE_SIZE, TEST_WORD_QUOTA);
    spi1_erase_sector(qts, spec, phys_off);

    mmu_map_slot0(qts, spec, TEST_PHYS_PAGE);
    g_assert_cmphex(qtest_readl(qts, spec->flash_win_base), ==, 0xFFFFFFFFU);
    g_assert_cmphex(qtest_readl(qts, spec->flash_win_base + M25P80_PAGE_SIZE),
                    ==, 0xFFFFFFFFU);

    qtest_quit(qts);
}

static void register_machine_test(const char *machine)
{
    const FlashCacheSpec *spec = find_spec(machine);
    g_autofree char *path = NULL;

    g_assert_nonnull(spec);
    path = g_strdup_printf("/esp/flash-cache-sync/%s", machine);
    qtest_add_data_func(path, spec, test_flash_cache_drains_inflight_writes);
}

static void register_flash_cache_sync_tests(void)
{
    esp_qtest_for_every_machine(register_machine_test);
}

ESP_QTEST_SUITE(register_flash_cache_sync_tests)

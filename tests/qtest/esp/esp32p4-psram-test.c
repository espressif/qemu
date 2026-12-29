/*
 * QTest for ESP32-P4 PSRAM MSPI0/MSPI1 (SPIMEM2/SPIMEM3):
 * Hex-PSRAM mode register read/write and RO protection, MSPI1 SYNC/BURST
 * transfers (including 64-byte FIFO, highpart, and 32 MiB address wrap),
 * PSRAM MMU page mapping (non-identity, aliasing, remapping, non-cacheable
 * window, configurable page sizes), and system reset.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "hw/misc/esp32p4_reg.h"
#include "hw/misc/esp32p4_psram_mem.h"
#include "esp-qtest.h"

#define P4_PSRAM_CMD                    0x000
#define P4_PSRAM_SMEM_AXI_ADDR_CTRL     0x178
#define P4_PSRAM_TIMING_CALI            0x180
#define P4_PSRAM_MMU_ITEM_CONTENT       0x37C
#define P4_PSRAM_MMU_ITEM_INDEX         0x380
#define P4_PSRAM_MMU_POWER_CTRL         0x384

#define P4_MSPI1_CMD                    0x000
#define P4_MSPI1_ADDR                   0x004
#define P4_MSPI1_USER                   0x018
#define P4_MSPI1_USER2                  0x020
#define P4_MSPI1_MOSI_DLEN              0x024
#define P4_MSPI1_MISO_DLEN              0x028
#define P4_MSPI1_MISC                   0x034
#define P4_MSPI1_W0                     0x058
#define P4_MSPI1_W8                     0x078

#define P4_MSPI1_CMD_USR                BIT(18)
#define P4_MSPI1_USER_MISO_HIGHPART     BIT(24)
#define P4_MSPI1_USER_MOSI_HIGHPART     BIT(25)
#define P4_MSPI1_USER_MOSI              BIT(27)
#define P4_MSPI1_USER_MISO              BIT(28)

#define AP_HEX_PSRAM_SYNC_READ          0x0000
#define AP_HEX_PSRAM_BURST_READ         0x2020
#define AP_HEX_PSRAM_REG_READ           0x4040
#define AP_HEX_PSRAM_SYNC_WRITE         0x8080
#define AP_HEX_PSRAM_BURST_WRITE        0xA0A0
#define AP_HEX_PSRAM_REG_WRITE          0xC0C0

#define P4_PSRAM_NONCACHE_BASE \
    (ESP32P4_PSRAM_WINDOW_BASE + 0x40000000U)

static void mspi1_write(QTestState *qts, uint16_t cmd, uint32_t addr,
                        const uint32_t *words, size_t nbytes,
                        uint32_t user_flags)
{
    uint32_t wbase = (user_flags & P4_MSPI1_USER_MOSI_HIGHPART) ?
                     P4_MSPI1_W8 : P4_MSPI1_W0;
    size_t nwords = (nbytes + 3) / 4;

    for (size_t i = 0; i < nwords; i++) {
        esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, wbase + i * 4, words[i]);
    }
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_USER,
                   P4_MSPI1_USER_MOSI | user_flags);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_USER2, cmd);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_MOSI_DLEN,
                   nbytes * 8 - 1);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_ADDR, addr);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_CMD,
                   P4_MSPI1_CMD_USR);
}

static void mspi1_read(QTestState *qts, uint16_t cmd, uint32_t addr,
                       uint32_t *words, size_t nbytes, uint32_t user_flags)
{
    uint32_t wbase = (user_flags & P4_MSPI1_USER_MISO_HIGHPART) ?
                     P4_MSPI1_W8 : P4_MSPI1_W0;
    size_t nwords = (nbytes + 3) / 4;

    for (size_t i = 0; i < nwords; i++) {
        esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, wbase + i * 4, 0);
    }
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_USER,
                   P4_MSPI1_USER_MISO | user_flags);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_USER2, cmd);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_MISO_DLEN,
                   nbytes * 8 - 1);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_ADDR, addr);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_CMD,
                   P4_MSPI1_CMD_USR);
    for (size_t i = 0; i < nwords; i++) {
        words[i] = esp_reg_readl(qts, DR_REG_PSRAM_MSPI1_BASE, wbase + i * 4);
    }
}

static void p4_mmu_write_entry(QTestState *qts, uint32_t idx, uint32_t val)
{
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI0_BASE, P4_PSRAM_MMU_ITEM_INDEX, idx);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI0_BASE, P4_PSRAM_MMU_ITEM_CONTENT,
                   val);
}

static void test_p4_psram_mspi1_mode_regs(void)
{
    QTestState *qts = qtest_init("-machine esp32p4");
    uint32_t w = 0;

    /* Read MR0..1 (vendor=0x0D), MR2..3 (KGD=6, density=7 / 32 MB), MR8 */
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x0, &w, 2, 0);
    g_assert_cmphex(w & 0xFFFF, ==, 0x0D00);

    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x2, &w, 2, 0);
    g_assert_cmphex(w & 0xFFFF, ==, 0x1000 | ((6U << 5) | 0x07U));

    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x8, &w, 1, 0);
    g_assert_cmphex(w & 0xFF, ==, 0x03);

    /* MSB-aligned register address also works */
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 1U << 24, &w, 1, 0);
    g_assert_cmphex(w & 0xFF, ==, 0x0D);

    /* Write MR0..1: MR0 updates, MR1 remains read-only */
    w = 0xFF30;
    mspi1_write(qts, AP_HEX_PSRAM_REG_WRITE, 0x0, &w, 2, 0);
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x0, &w, 2, 0);
    g_assert_cmphex(w & 0xFFFF, ==, 0x0D30);

    /* Write MR2..3: MR2 remains read-only, MR3 updates */
    w = 0x5500;
    mspi1_write(qts, AP_HEX_PSRAM_REG_WRITE, 0x2, &w, 2, 0);
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x2, &w, 2, 0);
    g_assert_cmphex(w & 0xFFFF, ==, 0x5500 | ((6U << 5) | 0x07U));

    /* Write MR4 and MR8 */
    w = 0x20;
    mspi1_write(qts, AP_HEX_PSRAM_REG_WRITE, 0x4, &w, 1, 0);
    w = 0x4B;
    mspi1_write(qts, AP_HEX_PSRAM_REG_WRITE, 0x8, &w, 1, 0);
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x4, &w, 1, 0);
    g_assert_cmphex(w & 0xFF, ==, 0x20);
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x8, &w, 1, 0);
    g_assert_cmphex(w & 0xFF, ==, 0x4B);

    /* System reset restores mode register defaults */
    esp_qtest_system_reset(qts);
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x0, &w, 2, 0);
    g_assert_cmphex(w & 0xFFFF, ==, 0x0D00);
    mspi1_read(qts, AP_HEX_PSRAM_REG_READ, 0x8, &w, 1, 0);
    g_assert_cmphex(w & 0xFF, ==, 0x03);

    qtest_quit(qts);
}

static void test_p4_psram_mspi1_rw_and_wrap(void)
{
    QTestState *qts = qtest_init("-machine esp32p4");
    uint32_t tx[16];
    uint32_t rx[16];
    uint32_t w = 0;

    /* 4-byte SYNC write/read (matches IDF s_check_psram_connected) */
    w = 0x5A6B7C8DU;
    mspi1_write(qts, AP_HEX_PSRAM_SYNC_WRITE, 0x0, &w, 4, 0);
    w = 0;
    mspi1_read(qts, AP_HEX_PSRAM_SYNC_READ, 0x0, &w, 4, 0);
    g_assert_cmphex(w, ==, 0x5A6B7C8DU);

    /* 64-byte full-FIFO SYNC write/read (matches DQS timing tuning) */
    for (size_t i = 0; i < 16; i++) {
        tx[i] = (uint32_t)(0xA5000000U | (i * 0x010203U));
    }
    mspi1_write(qts, AP_HEX_PSRAM_SYNC_WRITE, 0x80, tx, 64, 0);
    memset(rx, 0, sizeof(rx));
    mspi1_read(qts, AP_HEX_PSRAM_SYNC_READ, 0x80, rx, 64, 0);
    for (size_t i = 0; i < 16; i++) {
        g_assert_cmphex(rx[i], ==, tx[i]);
    }

    /* BURST write/read and highpart FIFO (W8..W15) */
    w = 0xCAFE1234U;
    mspi1_write(qts, AP_HEX_PSRAM_BURST_WRITE, 0x200, &w, 4,
                P4_MSPI1_USER_MOSI_HIGHPART);
    w = 0;
    mspi1_read(qts, AP_HEX_PSRAM_BURST_READ, 0x200, &w, 4,
               P4_MSPI1_USER_MISO_HIGHPART);
    g_assert_cmphex(w, ==, 0xCAFE1234U);

    /* Address wraps at 32 MiB, including cross-boundary writes */
    mspi1_read(qts, AP_HEX_PSRAM_SYNC_READ, ESP32P4_PSRAM_SIZE + 0x200, &w, 4,
               0);
    g_assert_cmphex(w, ==, 0xCAFE1234U);

    w = 0xA1B2C3D4U;
    mspi1_write(qts, AP_HEX_PSRAM_SYNC_WRITE, ESP32P4_PSRAM_SIZE - 2, &w, 4, 0);
    mspi1_read(qts, AP_HEX_PSRAM_SYNC_READ, 0x0, &w, 4, 0);
    g_assert_cmphex(w & 0xFFFF, ==, 0xA1B2);

    qtest_quit(qts);
}

static void test_p4_psram_mmu_mapping(void)
{
    QTestState *qts = qtest_init("-machine esp32p4");
    uint32_t w = 0;

    /* SPIMEM2 status and reset values */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI0_BASE, P4_PSRAM_CMD),
                    ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI0_BASE,
                                  P4_PSRAM_SMEM_AXI_ADDR_CTRL),
                    ==, 0xFC000000U);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI0_BASE,
                                  P4_PSRAM_TIMING_CALI),
                    ==, BIT(0));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI0_BASE,
                                  P4_PSRAM_MMU_POWER_CTRL),
                    ==, 0x13200004U);

    /* Non-identity mapping: vpage 2 (0x48020000) -> ppage 0 */
    p4_mmu_write_entry(qts, 2, P4_PSRAM_MMU_VALID_BIT | 0);
    qtest_writel(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x20040, 0xCAFEBABEU);
    g_assert_cmphex(qtest_readl(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x20040),
                    ==, 0xCAFEBABEU);
    /* Non-cacheable alias sees the same mapped page */
    g_assert_cmphex(qtest_readl(qts, P4_PSRAM_NONCACHE_BASE + 0x20040),
                    ==, 0xCAFEBABEU);
    /* Physical page 0 matches via MSPI1 */
    mspi1_read(qts, AP_HEX_PSRAM_SYNC_READ, 0x40, &w, 4, 0);
    g_assert_cmphex(w, ==, 0xCAFEBABEU);

    /* MSPI1 write to physical page 1 is visible through vpage 0 -> ppage 1 */
    w = 0xDEADC0DEU;
    mspi1_write(qts, AP_HEX_PSRAM_SYNC_WRITE, 0x10080, &w, 4, 0);
    p4_mmu_write_entry(qts, 0, P4_PSRAM_MMU_VALID_BIT | 1);
    g_assert_cmphex(qtest_readl(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x80),
                    ==, 0xDEADC0DEU);

    /* Aliasing: vpage 3 -> ppage 0 shares backing memory with vpage 2 */
    p4_mmu_write_entry(qts, 3, P4_PSRAM_MMU_VALID_BIT | 0);
    g_assert_cmphex(qtest_readl(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x30040),
                    ==, 0xCAFEBABEU);
    qtest_writel(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x30040, 0x13579BDFU);
    g_assert_cmphex(qtest_readl(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x20040),
                    ==, 0x13579BDFU);

    /* Remap vpage 3 -> ppage 1; ppage 0 remains intact */
    p4_mmu_write_entry(qts, 3, P4_PSRAM_MMU_VALID_BIT | 1);
    g_assert_cmphex(qtest_readl(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x30080),
                    ==, 0xDEADC0DEU);
    g_assert_cmphex(qtest_readl(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x20040),
                    ==, 0x13579BDFU);

    /* Configurable page size: 16 KiB (code 2 in bits [4:3]) */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI0_BASE, P4_PSRAM_MMU_POWER_CTRL,
                   (2U << 3) | BIT(2));
    w = 0x87654321U;
    mspi1_write(qts, AP_HEX_PSRAM_SYNC_WRITE, 0x4010, &w, 4, 0);
    p4_mmu_write_entry(qts, 1, P4_PSRAM_MMU_VALID_BIT | 1);
    g_assert_cmphex(qtest_readl(qts, ESP32P4_PSRAM_WINDOW_BASE + 0x4010),
                    ==, 0x87654321U);

    /* System reset clears MMU entries and restores defaults */
    esp_qtest_system_reset(qts);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI0_BASE, P4_PSRAM_MMU_ITEM_INDEX, 2);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI0_BASE,
                                  P4_PSRAM_MMU_ITEM_CONTENT),
                    ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI0_BASE,
                                  P4_PSRAM_MMU_POWER_CTRL),
                    ==, 0x13200004U);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI1_BASE, P4_MSPI1_MISC),
                    ==, BIT(1));

    qtest_quit(qts);
}

static void register_esp32p4_psram_tests(void)
{
    if (!qtest_has_machine("esp32p4")) {
        return;
    }

    qtest_add_func("/esp/esp32p4/psram/mspi1-mode-regs",
                   test_p4_psram_mspi1_mode_regs);
    qtest_add_func("/esp/esp32p4/psram/mspi1-rw-and-wrap",
                   test_p4_psram_mspi1_rw_and_wrap);
    qtest_add_func("/esp/esp32p4/psram/mmu-mapping",
                   test_p4_psram_mmu_mapping);
}

ESP_QTEST_SUITE(register_esp32p4_psram_tests)

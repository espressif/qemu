/*
 * QTests for ESP32-S31 machine peripherals:
 *   - SPI0 flash MMU dynamic page sizes (256 KB / 32 KB) and non-cache alias
 *   - Interrupt matrix INTR_STATUS_REG_0..5 and system-reset clearing
 *   - HP_SYS_CLKRST crypto resets and ECDSA software-key export/sign/verify
 *   - eFuse block program/read state machine
 *   - TIMG0 RTCCALI mux via HP_SYS_CLKRST.TIMERGRP0_TGRT_CTRL0
 *   - Synopsys DesignWare EMAC (MDIO PHY, CNNT_SYS, enhanced DMA loopback,
 *     address filtering, CRC error detection, PMT WoL, and IEEE 1588v2 PTP)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "hw/misc/esp32s31_reg.h"
#include "hw/misc/esp32s31_spi_mem.h"
#include "hw/misc/esp_aes.h"
#include "hw/misc/esp_ecdsa.h"
#include "hw/ssi/esp32c3_spi.h"
#include "hw/timer/esp_timg.h"
#include "esp-qtest.h"

#define S31_FLASH_CACHED_BASE        0x40000000
#define S31_FLASH_NONCACHE_BASE      0xA0000000
#define S31_SPI_MMU_CONTENT_OFF      0x37C
#define S31_SPI_MMU_INDEX_OFF        0x380
#define S31_SPI_MMU_POWER_CTRL_OFF   0x384

#define S31_INTMTX_STATUS0_OFF       0x2A8
#define S31_INTMTX_STATUS_WORDS      6

#define S31_CLKRST_CRYPTO_CTRL0_OFF  0x058
#define S31_CLKRST_TGRT_CTRL0_OFF    0x118
#define S31_CRYPTO_AES_RST_EN        BIT(5)
#define S31_CRYPTO_ECDSA_RST_EN      BIT(17)

#define S31_ECDSA_KEY0_OFF           0x040
#define S31_ECDSA_R_OFF              0x3E0
#define S31_ECDSA_S_OFF              0x410
#define S31_ECDSA_Z_OFF              0x440
#define S31_ECDSA_QAX_OFF            0x470
#define S31_ECDSA_QAY_OFF            0x4A0

#define S31_EFUSE_PGM_DATA0_OFF      0x000
#define S31_EFUSE_KEY0_DATA0_OFF     0x0A8 /* BLOCK4 word 0: 0x2C + 31 * 4 */
#define S31_EFUSE_CONF_OFF           0x1CC
#define S31_EFUSE_STATUS_OFF         0x1D4
#define S31_EFUSE_CMD_OFF            0x1D8
#define S31_EFUSE_INT_RAW_OFF        0x1DC
#define S31_EFUSE_INT_CLR_OFF        0x1E8

#define S31_EMAC_MAC_CFG_OFF         0x000
#define S31_EMAC_MAC_FF_OFF          0x004
#define S31_EMAC_GMII_ADDR_OFF       0x010
#define S31_EMAC_GMII_DATA_OFF       0x014
#define S31_EMAC_VERSION_OFF         0x020
#define S31_EMAC_PMT_CSR_OFF         0x02C
#define S31_EMAC_INT_ST_OFF          0x038
#define S31_EMAC_INT_MASK_OFF        0x03C
#define S31_EMAC_ADDR0_HI_OFF        0x040
#define S31_EMAC_ADDR0_LO_OFF        0x044
#define S31_EMAC_ADDR1_HI_OFF        0x048
#define S31_EMAC_ADDR1_LO_OFF        0x04C
#define S31_EMAC_ADDR8_HI_OFF        0x080
#define S31_EMAC_ADDR8_LO_OFF        0x084
#define S31_EMAC_ADDR9_HI_OFF        0x088

#define S31_EMAC_PTP_TSCR_OFF        0x700
#define S31_EMAC_PTP_SSIR_OFF        0x704
#define S31_EMAC_PTP_STSR_OFF        0x708
#define S31_EMAC_PTP_STSUR_OFF       0x710
#define S31_EMAC_PTP_STNSUR_OFF      0x714
#define S31_EMAC_PTP_TTSR_OFF        0x71C
#define S31_EMAC_PTP_TTNSR_OFF       0x720
#define S31_EMAC_PTP_TSSR_OFF        0x728

#define S31_EMAC_DMA_BMR_OFF         0x000
#define S31_EMAC_DMA_TPD_OFF         0x004
#define S31_EMAC_DMA_RX_BASE_OFF     0x00C
#define S31_EMAC_DMA_TX_BASE_OFF     0x010
#define S31_EMAC_DMA_STATUS_OFF      0x014
#define S31_EMAC_DMA_OMR_OFF         0x018
#define S31_EMAC_DMA_IEN_OFF         0x01C
#define S31_EMAC_DMA_HWFEAT_OFF      0x058

#define S31_CNNT_SDMMC_CTRL_OFF      0x038
#define S31_CNNT_EMAC_CTRL_OFF       0x03C
#define S31_CNNT_GMAC_CTRL0_OFF      0x060

#define S31_SDMMC_CTRL_OFF           0x000
#define S31_SDMMC_CLKDIV_OFF         0x008
#define S31_SDMMC_BLKSIZ_OFF         0x01C
#define S31_SDMMC_BYTCNT_OFF         0x020
#define S31_SDMMC_INTMASK_OFF        0x024
#define S31_SDMMC_CMDARG_OFF         0x028
#define S31_SDMMC_CMD_OFF            0x02C
#define S31_SDMMC_RESP0_OFF          0x030
#define S31_SDMMC_RINTSTS_OFF        0x044
#define S31_SDMMC_VERID_OFF          0x06C
#define S31_SDMMC_BMOD_OFF           0x080
#define S31_SDMMC_PLDMND_OFF         0x084
#define S31_SDMMC_DBADDR_OFF         0x088
#define S31_SDMMC_IDSTS_OFF          0x08C
#define S31_SDMMC_IDINTEN_OFF        0x090

static void s31_mmu_map(QTestState *qts, uint32_t vpage, uint32_t entry)
{
    esp_reg_writel(qts, DR_REG_FLASH_SPI0_BASE, S31_SPI_MMU_INDEX_OFF, vpage);
    esp_reg_writel(qts, DR_REG_FLASH_SPI0_BASE, S31_SPI_MMU_CONTENT_OFF, entry);
}

static void test_s31_spi_mmu_page_size(void)
{
    g_autofree char *img = NULL;
    int fd = g_file_open_tmp("esp32s31-flash-XXXXXX.bin", &img, NULL);
    g_assert_cmpint(fd, >=, 0);
    close(fd);

    const size_t img_size = 2 * 1024 * 1024;
    g_autofree uint8_t *buf = g_malloc0(img_size);
    const uint32_t m0 = 0x11223344;
    const uint32_t m32 = 0x55667788;
    const uint32_t m64 = 0x99AABBCC;
    const uint32_t m128 = 0xCAFEBABE;

    memcpy(buf + 0x00000, &m0, sizeof(m0));
    memcpy(buf + 0x08000, &m32, sizeof(m32));
    memcpy(buf + 0x10000, &m64, sizeof(m64));
    memcpy(buf + 0x20000, &m128, sizeof(m128));
    g_assert_true(g_file_set_contents(img, (const char *)buf, img_size, NULL));

    QTestState *qts = qtest_initf(
        "-machine esp32s31 -drive file=%s,if=mtd,format=raw", img);

    /* Reset page size is 256 KB (bits [4:3] == 0) */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_FLASH_SPI0_BASE,
                                  S31_SPI_MMU_POWER_CTRL_OFF),
                    ==, 0x13200000);
    s31_mmu_map(qts, 0, S31_MMU_VALID_BIT | 0);
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_CACHED_BASE), ==, m0);
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_NONCACHE_BASE), ==, m0);
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_CACHED_BASE + 0x8000), ==, m32);
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_CACHED_BASE + 0x20000), ==, m128);

    /* Switch to 32 KB pages (IDF default: bits [4:3] == 3 -> 0x13200018) */
    esp_reg_writel(qts, DR_REG_FLASH_SPI0_BASE, S31_SPI_MMU_POWER_CTRL_OFF,
                   0x13200018);
    s31_mmu_map(qts, 0, S31_MMU_VALID_BIT | 2); /* 0x40000000 -> flash 64 KB */
    s31_mmu_map(qts, 1, S31_MMU_VALID_BIT | 1); /* 0x40008000 -> flash 32 KB */
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_CACHED_BASE), ==, m64);
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_NONCACHE_BASE), ==, m64);
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_CACHED_BASE + 0x8000), ==, m32);

    /* Clearing valid bit invalidates the mapped window */
    s31_mmu_map(qts, 0, 0);
    g_assert_cmphex(qtest_readl(qts, S31_FLASH_CACHED_BASE), ==, 0xDEADBEEF);

    qtest_quit(qts);
    unlink(img);
}

static void test_s31_intmatrix_status_and_reset(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    for (int w = 0; w < S31_INTMTX_STATUS_WORDS; w++) {
        g_assert_cmphex(esp_reg_readl(qts, DR_REG_INTERRUPT_CORE0_BASE,
                                      S31_INTMTX_STATUS0_OFF + w * 4),
                        ==, 0);
    }

    const int sources[] = {
        S31_ETS_UART0_INTR_SOURCE,     /* word 0 */
        S31_ETS_AES_INTR_SOURCE,       /* word 1 */
        S31_ETS_ETH_MAC_INTR_SOURCE,   /* word 3 */
        S31_ETS_LP_EFUSE_INTR_SOURCE,  /* word 4 */
    };
    for (size_t i = 0; i < ARRAY_SIZE(sources); i++) {
        qtest_set_irq_in(qts, "/machine/intmatrix0", NULL, sources[i], 1);
    }
    for (size_t i = 0; i < ARRAY_SIZE(sources); i++) {
        const int w = sources[i] / 32;
        const int bit = sources[i] % 32;
        g_assert_cmphex(esp_reg_readl(qts, DR_REG_INTERRUPT_CORE0_BASE,
                                      S31_INTMTX_STATUS0_OFF + w * 4),
                        ==, BIT(bit));
    }

    /* Status registers are read-only */
    esp_reg_writel(qts, DR_REG_INTERRUPT_CORE0_BASE, S31_INTMTX_STATUS0_OFF, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_INTERRUPT_CORE0_BASE,
                                  S31_INTMTX_STATUS0_OFF),
                    ==, BIT(S31_ETS_UART0_INTR_SOURCE));

    /* System reset clears all pending levels */
    esp_qtest_system_reset(qts);
    for (int w = 0; w < S31_INTMTX_STATUS_WORDS; w++) {
        g_assert_cmphex(esp_reg_readl(qts, DR_REG_INTERRUPT_CORE0_BASE,
                                      S31_INTMTX_STATUS0_OFF + w * 4),
                        ==, 0);
    }

    qtest_quit(qts);
}

static void write_words(QTestState *qts, uint32_t base, uint32_t off,
                        const uint32_t *words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        esp_reg_writel(qts, base, off + i * 4, words[i]);
    }
}

static void read_words(QTestState *qts, uint32_t base, uint32_t off,
                       uint32_t *words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        words[i] = esp_reg_readl(qts, base, off + i * 4);
    }
}

static void test_s31_crypto_reset_and_ecdsa_sw_key(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    /* HP_SYS_CLKRST.CRYPTO_CTRL0 AES reset clears AES_DMA_ENABLE_REG */
    esp_reg_writel(qts, DR_REG_AES_BASE, A_AES_DMA_ENA_REG, 1);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_AES_BASE, A_AES_DMA_ENA_REG),
                    ==, 1);
    const uint32_t ctrl0 = esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE,
                                         S31_CLKRST_CRYPTO_CTRL0_OFF);
    esp_reg_writel(qts, DR_REG_HP_SYS_CLKRST_BASE, S31_CLKRST_CRYPTO_CTRL0_OFF,
                   ctrl0 | S31_CRYPTO_AES_RST_EN);
    esp_reg_writel(qts, DR_REG_HP_SYS_CLKRST_BASE, S31_CLKRST_CRYPTO_CTRL0_OFF,
                   ctrl0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_AES_BASE, A_AES_DMA_ENA_REG),
                    ==, 0);

    /* Key writes in IDLE state must be ignored */
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, S31_ECDSA_KEY0_OFF, 0x12345678);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_ECDSA_BASE, S31_ECDSA_KEY0_OFF),
                    ==, 0);

    /* Export P-256 public key for d = 7, then sign and verify a digest */
    const uint32_t priv_d[8] = { 7, 0, 0, 0, 0, 0, 0, 0 };
    const uint32_t nonce_k[8] = { 11, 0, 0, 0, 0, 0, 0, 0 };
    const uint32_t digest_z[8] = {
        0x11223344, 0x55667788, 0x99AABBCC, 0xDDEEFF00,
        0x01234567, 0x89ABCDEF, 0x13579BDF, 0x2468ACE0,
    };
    uint32_t qax[8], qay[8], sig_r[8], sig_s[8];

    /* Mode 2 (EXPORT_PUBKEY), curve 1 (P-256), USE_HARDWARE_KEY=0 */
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_CONF, (1U << 2) | 2U);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_START_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_ECDSA_BASE, A_ECDSA_STATE),
                     ==, 1); /* LOAD */
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_KEY0_OFF, priv_d, 8);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_LOAD_DONE_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_ECDSA_BASE, A_ECDSA_STATE),
                     ==, 2); /* GET */
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_ECDSA_BASE, A_ECDSA_RESULT),
                     ==, 1);
    read_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_QAX_OFF, qax, 8);
    read_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_QAY_OFF, qay, 8);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_GET_DONE_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_ECDSA_BASE, A_ECDSA_STATE),
                     ==, 0); /* IDLE */

    /* Mode 1 (SIGN_GEN), curve 1 (P-256), SW_K=1 (bit 4), SW_Z=1 (bit 5) */
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_CONF,
                   BIT(5) | BIT(4) | (1U << 2) | 1U);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_START_MASK);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_KEY0_OFF, priv_d, 8);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_Z_OFF, digest_z, 8);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_QAX_OFF, nonce_k, 8);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_LOAD_DONE_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_ECDSA_BASE, A_ECDSA_RESULT),
                     ==, 1);
    read_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_R_OFF, sig_r, 8);
    read_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_S_OFF, sig_s, 8);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_GET_DONE_MASK);

    /* Mode 0 (VERIFY) accepts (sig_r, sig_s) and rejects corrupted sig_r */
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_CONF, BIT(5) | (1U << 2));
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_START_MASK);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_R_OFF, sig_r, 8);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_S_OFF, sig_s, 8);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_Z_OFF, digest_z, 8);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_QAX_OFF, qax, 8);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_QAY_OFF, qay, 8);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_LOAD_DONE_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_ECDSA_BASE, A_ECDSA_RESULT),
                     ==, 1);

    sig_r[0] ^= 1;
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_START_MASK);
    write_words(qts, DR_REG_ECDSA_BASE, S31_ECDSA_R_OFF, sig_r, 8);
    esp_reg_writel(qts, DR_REG_ECDSA_BASE, A_ECDSA_START,
                   R_ECDSA_START_LOAD_DONE_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_ECDSA_BASE, A_ECDSA_RESULT),
                     ==, 0);

    /* ECDSA peripheral reset via HP_SYS_CLKRST clears the software key */
    esp_reg_writel(qts, DR_REG_HP_SYS_CLKRST_BASE, S31_CLKRST_CRYPTO_CTRL0_OFF,
                   ctrl0 | S31_CRYPTO_ECDSA_RST_EN);
    esp_reg_writel(qts, DR_REG_HP_SYS_CLKRST_BASE, S31_CLKRST_CRYPTO_CTRL0_OFF,
                   ctrl0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_ECDSA_BASE, S31_ECDSA_KEY0_OFF),
                    ==, 0);

    qtest_quit(qts);
}

static void test_s31_efuse_program_and_read(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EFUSE_BASE, S31_EFUSE_STATUS_OFF),
                    ==, 1); /* IDLE */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EFUSE_BASE,
                                  S31_EFUSE_KEY0_DATA0_OFF), ==, 0);

    /* Program word 0 of BLOCK4 (KEY0) */
    esp_reg_writel(qts, DR_REG_EFUSE_BASE, S31_EFUSE_PGM_DATA0_OFF, 0xA55A1234);
    esp_reg_writel(qts, DR_REG_EFUSE_BASE, S31_EFUSE_CONF_OFF, 0x5A5A);
    esp_reg_writel(qts, DR_REG_EFUSE_BASE, S31_EFUSE_CMD_OFF,
                   (4U << 2) | BIT(1));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EFUSE_BASE,
                                  S31_EFUSE_INT_RAW_OFF) & BIT(1), ==, BIT(1));
    esp_reg_writel(qts, DR_REG_EFUSE_BASE, S31_EFUSE_INT_CLR_OFF, BIT(1));

    /* Read back BLOCK4 */
    esp_reg_writel(qts, DR_REG_EFUSE_BASE, S31_EFUSE_CONF_OFF, 0x5AA5);
    esp_reg_writel(qts, DR_REG_EFUSE_BASE, S31_EFUSE_CMD_OFF, BIT(0));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EFUSE_BASE,
                                  S31_EFUSE_INT_RAW_OFF) & BIT(0), ==, BIT(0));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EFUSE_BASE,
                                  S31_EFUSE_KEY0_DATA0_OFF), ==, 0xA55A1234);

    qtest_quit(qts);
}

static uint32_t s31_timg0_cali(QTestState *qts, uint32_t src, uint32_t div,
                               uint32_t cycles)
{
    /* TIMERGRP0_TGRT_CTRL0: [0]=en, [4:1]=src, [20:5]=div-1 */
    const uint32_t ctrl = BIT(0) | ((src & 0xf) << 1) | (((div - 1) & 0xffff) << 5);
    esp_reg_writel(qts, DR_REG_HP_SYS_CLKRST_BASE, S31_CLKRST_TGRT_CTRL0_OFF,
                   ctrl);

    uint32_t cfg = FIELD_DP32(0, TIMG_RTCCALICFG, MAX, cycles);
    esp_reg_writel(qts, DR_REG_TIMERGROUP0_BASE, A_TIMG_RTCCALICFG, cfg);
    esp_reg_writel(qts, DR_REG_TIMERGROUP0_BASE, A_TIMG_RTCCALICFG,
                   cfg | R_TIMG_RTCCALICFG_START_MASK);

    g_assert_cmpuint(FIELD_EX32(esp_reg_readl(qts, DR_REG_TIMERGROUP0_BASE,
                                              A_TIMG_RTCCALICFG),
                                TIMG_RTCCALICFG, RDY), ==, 1);
    return FIELD_EX32(esp_reg_readl(qts, DR_REG_TIMERGROUP0_BASE,
                                    A_TIMG_RTCCALICFG1),
                      TIMG_RTCCALICFG1, VALUE);
}

static void test_s31_timg0_rtccali_mux(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    /* XTAL (src 12, 40 MHz) / 1 against 40 MHz XTAL -> 1:1 ratio */
    const uint32_t xtal_val = s31_timg0_cali(qts, 12, 1, 100);
    g_assert_cmpuint(xtal_val, ==, 100);

    /* XTAL / 4 (10 MHz) -> 4x as many 40 MHz cycles */
    const uint32_t xtal_div4 = s31_timg0_cali(qts, 12, 4, 100);
    g_assert_cmpuint(xtal_div4, ==, 400);

    /* RC_SLOW (src 8, 136 kHz) -> 100 * 40e6 / 136e3 == 29411 */
    const uint32_t rc_slow = s31_timg0_cali(qts, 8, 1, 100);
    g_assert_cmpuint(rc_slow, >=, 29400);
    g_assert_cmpuint(rc_slow, <=, 29420);

    qtest_quit(qts);
}

static uint16_t s31_emac_phy_read(QTestState *qts, uint8_t addr, uint8_t reg)
{
    uint32_t cmd = ((uint32_t)addr << 11) | ((uint32_t)reg << 6) | BIT(0);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_GMII_ADDR_OFF, cmd);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE,
                                  S31_EMAC_GMII_ADDR_OFF) & BIT(0), ==, 0);
    return esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_GMII_DATA_OFF) &
           0xFFFF;
}

static void s31_emac_phy_write(QTestState *qts, uint8_t addr, uint8_t reg,
                               uint16_t val)
{
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_GMII_DATA_OFF, val);
    uint32_t cmd = ((uint32_t)addr << 11) | ((uint32_t)reg << 6) |
                   BIT(1) | BIT(0);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_GMII_ADDR_OFF, cmd);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE,
                                  S31_EMAC_GMII_ADDR_OFF) & BIT(0), ==, 0);
}

static void test_s31_emac_phy_and_filters(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    /* Version & HWFEATURE reflect DWMAC 3.70a + GbE + PTP + Enhanced Desc */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_VERSION_OFF),
                    ==, 0x37);
    uint32_t hwfeat = esp_reg_readl(qts, DR_REG_EMAC_DMA_BASE,
                                    S31_EMAC_DMA_HWFEAT_OFF);
    g_assert_true((hwfeat & (BIT(0) | BIT(1) | BIT(13) | BIT(24))) ==
                  (BIT(0) | BIT(1) | BIT(13) | BIT(24)));
    g_assert_cmpuint((hwfeat >> 28) & 0x7, ==, 1); /* RGMII default */

    /* MDIO PHY at address 0 responds; unpopulated address 1 returns 0xFFFF */
    uint16_t id1 = s31_emac_phy_read(qts, 0, 2);
    g_assert_cmphex(id1, !=, 0x0000);
    g_assert_cmphex(id1, !=, 0xFFFF);
    g_assert_cmphex(s31_emac_phy_read(qts, 1, 2), ==, 0xFFFF);

    /* RGMII exposes 1000BASE-T extended status; RMII switches to 10/100M */
    g_assert_true((s31_emac_phy_read(qts, 0, 1) & BIT(8)) != 0);
    g_assert_true((s31_emac_phy_read(qts, 0, 15) & (BIT(13) | BIT(12))) != 0);

    esp_reg_writel(qts, DR_REG_CNNT_SYS_BASE, S31_CNNT_GMAC_CTRL0_OFF,
                   4U << 2); /* RMII */
    g_assert_cmpuint((esp_reg_readl(qts, DR_REG_EMAC_DMA_BASE,
                                    S31_EMAC_DMA_HWFEAT_OFF) >> 28) & 0x7,
                     ==, 4);
    g_assert_cmphex(s31_emac_phy_read(qts, 0, 1) & BIT(8), ==, 0);
    g_assert_cmphex(s31_emac_phy_read(qts, 0, 15), ==, 0);

    esp_reg_writel(qts, DR_REG_CNNT_SYS_BASE, S31_CNNT_GMAC_CTRL0_OFF,
                   1U << 2); /* Back to RGMII */
    s31_emac_phy_write(qts, 0, 0, BIT(15)); /* PHY soft reset */
    g_assert_cmphex(s31_emac_phy_read(qts, 0, 0) & BIT(15), ==, 0);
    g_assert_true((s31_emac_phy_read(qts, 0, 1) & (BIT(8) | BIT(2))) ==
                  (BIT(8) | BIT(2)));

    /* MAC Addr 0 AE bit is hardwired 1; Addr 1..8 R/W; Addr 9 unimplemented */
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_HI_OFF, 0x00001234);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_HI_OFF),
                    ==, 0x80001234);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR8_HI_OFF, 0x80005678);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR8_LO_OFF, 0x11223344);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR8_HI_OFF),
                    ==, 0x80005678);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR8_LO_OFF),
                    ==, 0x11223344);
    /* Sub-word accesses (emitted by GCC for byte/halfword bitfield reads) */
    g_assert_cmphex(qtest_readw(qts,
                                DR_REG_EMAC_BASE + S31_EMAC_ADDR8_LO_OFF + 2),
                    ==, 0x1122);
    g_assert_cmphex(qtest_readb(qts,
                                DR_REG_EMAC_BASE + S31_EMAC_ADDR8_LO_OFF + 3),
                    ==, 0x11);
    qtest_writeb(qts, DR_REG_EMAC_BASE + S31_EMAC_ADDR8_LO_OFF + 2, 0xAA);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR8_LO_OFF),
                    ==, 0x11AA3344);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR9_HI_OFF, 0x80009ABC);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR9_HI_OFF),
                    ==, 0);

    /* CNNT_SYS EMAC reset restores defaults */
    esp_reg_writel(qts, DR_REG_CNNT_SYS_BASE, S31_CNNT_EMAC_CTRL_OFF, BIT(1));
    esp_reg_writel(qts, DR_REG_CNNT_SYS_BASE, S31_CNNT_EMAC_CTRL_OFF, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_HI_OFF),
                    ==, 0x8000FFFF);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR8_HI_OFF),
                    ==, 0x0000FFFF);

    qtest_quit(qts);
}

static bool s31_emac_irq_pending(QTestState *qts)
{
    const int w = S31_ETS_ETH_MAC_INTR_SOURCE / 32;
    const int bit = S31_ETS_ETH_MAC_INTR_SOURCE % 32;
    uint32_t st = esp_reg_readl(qts, DR_REG_INTERRUPT_CORE0_BASE,
                                S31_INTMTX_STATUS0_OFF + w * 4);
    return (st & BIT(bit)) != 0;
}

static void test_s31_emac_dma_loopback_and_ptp(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    const uint32_t ram = 0x2F010000;
    const uint32_t rx_desc = ram + 0x000;
    const uint32_t tx_desc0 = ram + 0x100;
    const uint32_t tx_desc1 = ram + 0x120;
    const uint32_t rx_buf = ram + 0x400;
    const uint32_t tx_buf0 = ram + 0x800;
    const uint32_t tx_buf1 = ram + 0x900;

    /* Reset EMAC and enable enhanced 32-byte descriptors */
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_BMR_OFF, BIT(0));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_DMA_BASE,
                                  S31_EMAC_DMA_BMR_OFF) & BIT(0), ==, 0);
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_BMR_OFF, BIT(7));

    /* Set primary MAC address 02:12:34:56:78:9A */
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_HI_OFF, 0x80009A78);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_LO_OFF, 0x56341202);

    /* Configure PTP: digital rollover, TS for all frames, init to 100.5s */
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_INT_MASK_OFF,
                   ~(uint32_t)BIT(9));
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_SSIR_OFF, 25);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_STSUR_OFF, 100);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_STNSUR_OFF, 500000000);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_TSCR_OFF,
                   BIT(0) | BIT(2) | BIT(8) | BIT(9));
    g_assert_cmpuint(esp_reg_readl(qts, DR_REG_EMAC_BASE,
                                   S31_EMAC_PTP_STSR_OFF), ==, 100);

    /* Program target time 100.6s and step clock by 150ms -> TTI interrupt */
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_TTSR_OFF, 100);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_TTNSR_OFF, 600000000);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_TSCR_OFF,
                   BIT(0) | BIT(4) | BIT(8) | BIT(9));
    g_assert_false(s31_emac_irq_pending(qts));
    qtest_clock_step(qts, 150000000);
    g_assert_true(s31_emac_irq_pending(qts));
    g_assert_true((esp_reg_readl(qts, DR_REG_EMAC_DMA_BASE,
                                 S31_EMAC_DMA_STATUS_OFF) & BIT(29)) != 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_TSSR_OFF),
                    ==, BIT(1));
    g_assert_false(s31_emac_irq_pending(qts));

    /* Set up chained RX desc (1536B) and 2-segment TX frame (32+32=64B) */
    uint8_t frame[64];
    const uint8_t dst_mac[6] = { 0x02, 0x12, 0x34, 0x56, 0x78, 0x9A };
    memcpy(frame, dst_mac, 6);
    memcpy(frame + 6, dst_mac, 6);
    frame[12] = 0x22;
    frame[13] = 0x22;
    for (int i = 14; i < 64; i++) {
        frame[i] = (uint8_t)i;
    }
    qtest_memwrite(qts, tx_buf0, frame, 32);
    qtest_memwrite(qts, tx_buf1, frame + 32, 32);

    /* RX descriptor (RCH=BIT(14), RBS1=1536, OWN=BIT(31)) */
    qtest_writel(qts, rx_desc + 0x04, BIT(14) | 1536);
    qtest_writel(qts, rx_desc + 0x08, rx_buf);
    qtest_writel(qts, rx_desc + 0x0C, rx_desc);
    qtest_writel(qts, rx_desc + 0x00, BIT(31));

    /* TX desc 0 (FS|TCH|TTSE|OWN) -> TX desc 1 (LS|IC|TCH|OWN) */
    qtest_writel(qts, tx_desc0 + 0x04, 32);
    qtest_writel(qts, tx_desc0 + 0x08, tx_buf0);
    qtest_writel(qts, tx_desc0 + 0x0C, tx_desc1);
    qtest_writel(qts, tx_desc1 + 0x04, 32);
    qtest_writel(qts, tx_desc1 + 0x08, tx_buf1);
    qtest_writel(qts, tx_desc1 + 0x0C, tx_desc0);
    qtest_writel(qts, tx_desc1 + 0x00, BIT(31) | BIT(30) | BIT(29) | BIT(20));
    qtest_writel(qts, tx_desc0 + 0x00, BIT(31) | BIT(28) | BIT(25) | BIT(20));

    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_RX_BASE_OFF,
                   rx_desc);
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_TX_BASE_OFF,
                   tx_desc0);
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_IEN_OFF,
                   BIT(6) | BIT(16)); /* RIE | NIE */
    /* Enable MAC TX/RX + Full Duplex + Internal Loopback */
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_MAC_CFG_OFF,
                   BIT(2) | BIT(3) | BIT(11) | BIT(12));
    /* Start DMA RX and TX */
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_OMR_OFF,
                   BIT(1) | BIT(13));

    /* Verify TX completion + TX timestamp */
    g_assert_cmphex(qtest_readl(qts, tx_desc0) & BIT(31), ==, 0);
    uint32_t tdes0_1 = qtest_readl(qts, tx_desc1);
    g_assert_cmphex(tdes0_1 & BIT(31), ==, 0);
    g_assert_true((tdes0_1 & BIT(17)) != 0); /* TTSS */
    g_assert_cmpuint(qtest_readl(qts, tx_desc1 + 0x1C), >=, 100);

    /* Verify RX completion, length (64 + 4 FCS = 68), payload, TS, IRQ */
    uint32_t rdes0 = qtest_readl(qts, rx_desc);
    g_assert_cmphex(rdes0 & BIT(31), ==, 0);
    g_assert_true((rdes0 & (BIT(9) | BIT(8) | BIT(7))) ==
                  (BIT(9) | BIT(8) | BIT(7))); /* FS | LS | TSAvail */
    g_assert_cmphex(rdes0 & BIT(15), ==, 0); /* No errors */
    g_assert_cmpuint((rdes0 >> 16) & 0x3FFF, ==, 68);
    g_assert_cmpuint(qtest_readl(qts, rx_desc + 0x1C), >=, 100);
    uint8_t got[64];
    qtest_memread(qts, rx_buf, got, 64);
    g_assert_cmpmem(got, 64, frame, 64);
    g_assert_true(s31_emac_irq_pending(qts));

    /* Clear RI | NIS */
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_STATUS_OFF,
                   BIT(6) | BIT(16));
    g_assert_false(s31_emac_irq_pending(qts));

    /* Bad CRC frame (TDES0.DC = BIT(27)) sets RDES0.CE | RDES0.ES */
    qtest_writel(qts, rx_desc + 0x00, BIT(31));
    qtest_writel(qts, tx_desc0 + 0x04, 64);
    qtest_memwrite(qts, tx_buf0, frame, 64);
    qtest_writel(qts, tx_desc0 + 0x0C, tx_desc0);
    qtest_writel(qts, tx_desc0 + 0x00,
                 BIT(31) | BIT(29) | BIT(28) | BIT(27) | BIT(20));
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_TPD_OFF, 0);
    rdes0 = qtest_readl(qts, rx_desc);
    g_assert_cmphex(rdes0 & BIT(31), ==, 0);
    g_assert_true((rdes0 & (BIT(15) | BIT(1))) == (BIT(15) | BIT(1)));

    /* DA filter drops unknown unicast, accepts once added to MAC_ADDR1 */
    uint8_t other_frame[64];
    memcpy(other_frame, frame, 64);
    other_frame[5] = 0xBB;
    qtest_memwrite(qts, tx_buf0, other_frame, 64);
    qtest_writel(qts, rx_desc + 0x00, BIT(31));
    qtest_writel(qts, tx_desc0 + 0x00, BIT(31) | BIT(29) | BIT(28) | BIT(20));
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_TPD_OFF, 0);
    g_assert_true((qtest_readl(qts, rx_desc) & BIT(31)) != 0); /* dropped */

    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR1_HI_OFF, 0x8000BB78);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR1_LO_OFF, 0x56341202);
    qtest_writel(qts, tx_desc0 + 0x00, BIT(31) | BIT(29) | BIT(28) | BIT(20));
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_TPD_OFF, 0);
    g_assert_cmphex(qtest_readl(qts, rx_desc) & BIT(31), ==, 0); /* accepted */

    /* PMT Wake-on-LAN Magic Packet wakes MAC and raises GPI interrupt */
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_STATUS_OFF, 0x1E7FF);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_INT_MASK_OFF,
                   ~(uint32_t)BIT(3));
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_PMT_CSR_OFF,
                   BIT(1) | BIT(0));
    uint8_t magic[128];
    memset(magic, 0xFF, 6);
    memcpy(magic + 6, dst_mac, 6);
    magic[12] = 0x08;
    magic[13] = 0x42;
    memset(magic + 14, 0xFF, 6);
    for (int i = 0; i < 16; i++) {
        memcpy(magic + 20 + i * 6, dst_mac, 6);
    }
    qtest_memwrite(qts, tx_buf0, magic, 116);
    qtest_writel(qts, tx_desc0 + 0x04, 116);
    qtest_writel(qts, tx_desc0 + 0x00, BIT(31) | BIT(29) | BIT(28) | BIT(20));
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_TPD_OFF, 0);
    g_assert_true(s31_emac_irq_pending(qts));
    g_assert_true((esp_reg_readl(qts, DR_REG_EMAC_DMA_BASE,
                                 S31_EMAC_DMA_STATUS_OFF) & BIT(28)) != 0);
    uint32_t pmt = esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_PMT_CSR_OFF);
    g_assert_true((pmt & BIT(5)) != 0);  /* MGKPRCVD */
    g_assert_cmphex(pmt & BIT(0), ==, 0); /* PWRDWN cleared */
    g_assert_false(s31_emac_irq_pending(qts));

    qtest_quit(qts);
}

static void test_s31_psram_mspi1(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    /* Read AP Octal PSRAM MR1 (vendor=0x0D) and MR2 (KGD=6, density=7) */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x18, BIT(28)); /* USR_MISO */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x20, 0x4040);  /* REG_READ */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x28, 7);       /* 1 byte */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x04, 1);       /* MR1 */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x00, BIT(18)); /* USR */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI1_BASE, 0x58) & 0xFF,
                    ==, 0x0D);

    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x04, 2);       /* MR2 */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x00, BIT(18));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI1_BASE, 0x58) & 0xFF,
                    ==, (6U << 5) | 0x07U);

    /* Sync write 4 bytes to PSRAM offset 0x100, then sync read back */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x58, 0xDEADBEEF);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x18, BIT(27)); /* USR_MOSI */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x20, 0x8080);  /* WRITE */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x24, 31);      /* 4 bytes */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x04, 0x100);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x00, BIT(18));

    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x58, 0);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x18, BIT(28)); /* USR_MISO */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x20, 0x0000);  /* READ */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x28, 31);      /* 4 bytes */
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x04, 0x100);
    esp_reg_writel(qts, DR_REG_PSRAM_MSPI1_BASE, 0x00, BIT(18));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_PSRAM_MSPI1_BASE, 0x58),
                    ==, 0xDEADBEEF);

    qtest_quit(qts);
}

static void test_s31_sclic_delegation(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");
    const uint32_t line16_off = 0x1000 + 16 * 4;
    const uint32_t line17_off = 0x1000 + 17 * 4;

    /* Out of reset: cliccfg/scliccfg/sclicinfo/sclicthresh read 0 */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CLIC_BASE, 0x00), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x00), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x04), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x08), ==, 0);

    /* scliccfg aliases [27:24] (unlbits) and [19:16] (snlbits), clamped to 8 */
    esp_reg_writel(qts, DR_REG_CLIC_BASE, 0x00, 0x03030003);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x00), ==,
                    0x03030000);
    esp_reg_writel(qts, DR_REG_SCLIC_BASE, 0x00, 0x0405003F);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x00), ==,
                    0x04050000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CLIC_BASE, 0x00), ==,
                    0x04050003);

    /* Set cliccfg nmbits=1 (bits [5:4]), delegate line 16 to S, keep 17 in M */
    esp_reg_writel(qts, DR_REG_CLIC_BASE, 0x00, 0x03030013);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x00), ==,
                    0x03030000);
    esp_reg_writel(qts, DR_REG_SCLIC_BASE, 0x00, 0xFFFFFFFF);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x00), ==,
                    0x08080000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CLIC_BASE, 0x00), ==,
                    0x08080013);
    esp_reg_writel(qts, DR_REG_SCLIC_BASE, 0x00, 0x00000000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CLIC_BASE, 0x00), ==,
                    0x00000013);

    esp_reg_writel(qts, DR_REG_CLIC_BASE, line16_off, (1U << 22));
    esp_reg_writel(qts, DR_REG_CLIC_BASE, line17_off,
                   (3U << 22) | (0x40U << 24));

    /* S-mode bank sees line 16 and can set IE/prio, but cannot alter mode */
    esp_reg_writel(qts, DR_REG_SCLIC_BASE, line16_off,
                   (0x80U << 24) | (3U << 22) | BIT(8));
    uint32_t s16 = esp_reg_readl(qts, DR_REG_SCLIC_BASE, line16_off);
    g_assert_cmphex(s16 & (0xFFU << 24), ==, 0x9FU << 24);
    g_assert_cmphex((s16 >> 22) & 0x3, ==, 1); /* mode stayed S */
    g_assert_true((s16 & BIT(8)) != 0);

    /* S-mode bank hides M-mode line 17 and ignores writes to it */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, line17_off), ==, 0);
    esp_reg_writel(qts, DR_REG_SCLIC_BASE, line17_off, (0xF0U << 24) | BIT(8));
    uint32_t m17 = esp_reg_readl(qts, DR_REG_CLIC_BASE, line17_off);
    g_assert_cmphex(m17 & (0xFFU << 24), ==, 0x5FU << 24);
    g_assert_cmphex(m17 & BIT(8), ==, 0);

    /* MMIO sclicintthresh (+0x08) is RAZ/WI (S-mode uses sintthresh CSR) */
    esp_reg_writel(qts, DR_REG_SCLIC_BASE, 0x08, 0xFFFFFFFF);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x08), ==, 0);

    qtest_quit(qts);
}

static bool s31_irq_pending(QTestState *qts, int src)
{
    uint32_t st = esp_reg_readl(qts, DR_REG_INTERRUPT_CORE0_BASE,
                                S31_INTMTX_STATUS0_OFF + (src / 32) * 4);
    return (st & BIT(src % 32)) != 0;
}

static void test_s31_spi1_irq_and_wel(void)
{
    g_autofree char *img = NULL;
    int fd = g_file_open_tmp("esp32s31-spi1-XXXXXX.bin", &img, NULL);
    g_assert_cmpint(fd, >=, 0);
    g_assert_cmpint(ftruncate(fd, 16 * 1024 * 1024), ==, 0);
    close(fd);

    QTestState *qts = qtest_initf(
        "-machine esp32s31 -drive file=%s,if=mtd,format=raw", img);

    /* Enable MST_ST_END (bit 4) and WPE_END (bit 2) */
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_INT_ENA,
                   R_SPI_MEM_INT_ENA_MST_ST_END_INT_ENA_MASK |
                   R_SPI_MEM_INT_ENA_WPE_END_INT_ENA_MASK);
    g_assert_false(s31_irq_pending(qts, S31_ETS_MSPI_FLASH_INTR_SOURCE));

    /* User RDID (0x9F) -> gd25q128 (0xC8 0x40 0x18) + MST_ST_END IRQ */
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_USER,
                   R_SPI_MEM_USER_USR_COMMAND_MASK |
                   R_SPI_MEM_USER_USR_MISO_MASK);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_USER2,
                   (7U << 28) | 0x9FU);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_MISO_DLEN, 23);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_CMD,
                   R_SPI_MEM_CMD_USR_MASK);
    g_assert_true(s31_irq_pending(qts, S31_ETS_MSPI_FLASH_INTR_SOURCE));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SPI1_BASE, A_SPI_MEM_INT_ST),
                    ==, R_SPI_MEM_INT_ST_MST_ST_END_INT_ST_MASK);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SPI1_BASE, A_SPI_MEM_W0) &
                    0xFFFFFF, ==, 0x1840C8);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_INT_CLR, 0x1F);
    g_assert_false(s31_irq_pending(qts, S31_ETS_MSPI_FLASH_INTR_SOURCE));

    /* WREN sets WEL; FLASH_SE raises WPE_END and clears WEL */
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_CMD,
                   R_SPI_MEM_CMD_FLASH_WREN_MASK);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_INT_CLR, 0x1F);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_CMD,
                   R_SPI_MEM_CMD_FLASH_RDSR_MASK);
    g_assert_true((esp_reg_readl(qts, DR_REG_SPI1_BASE, A_SPI_MEM_RD_STATUS) &
                   BIT(1)) != 0);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_INT_CLR, 0x1F);

    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_USER1, 23U << 26);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_ADDR, 0x001000);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_CMD,
                   R_SPI_MEM_CMD_FLASH_SE_MASK);
    g_assert_true(s31_irq_pending(qts, S31_ETS_MSPI_FLASH_INTR_SOURCE));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SPI1_BASE, A_SPI_MEM_INT_ST),
                    ==, R_SPI_MEM_INT_ST_MST_ST_END_INT_ST_MASK |
                        R_SPI_MEM_INT_ST_WPE_END_INT_ST_MASK);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_INT_CLR, 0x1F);

    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MEM_CMD,
                   R_SPI_MEM_CMD_FLASH_RDSR_MASK);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SPI1_BASE, A_SPI_MEM_RD_STATUS) &
                    BIT(1), ==, 0);

    qtest_quit(qts);
    unlink(img);
}

static uint32_t s31_sdmmc_cmd(QTestState *qts, uint32_t cmd_flags, uint32_t arg)
{
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_RINTSTS_OFF, 0xFFFFFFFF);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_CMDARG_OFF, arg);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_CMD_OFF,
                   cmd_flags | BIT(31));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_CMD_OFF) &
                    BIT(31), ==, 0);
    return esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_RINTSTS_OFF);
}

static void test_s31_sdmmc_dma_and_reset(void)
{
    g_autofree char *img = NULL;
    int fd = g_file_open_tmp("esp32s31-sd-XXXXXX.bin", &img, NULL);
    g_assert_cmpint(fd, >=, 0);
    g_assert_cmpint(ftruncate(fd, 1024 * 1024), ==, 0);
    close(fd);

    QTestState *qts = qtest_initf(
        "-machine esp32s31 -drive file=%s,if=sd,format=raw", img);

    /* VERID, CLKDIV R/W, BMOD SWR self-clear, and CNNT_SYS SDMMC reset */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_VERID_OFF),
                    ==, 0x5432270A);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_CLKDIV_OFF, 0x00000402);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_CLKDIV_OFF),
                    ==, 0x00000402);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_BMOD_OFF, BIT(0) | BIT(7));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_BMOD_OFF),
                    ==, BIT(7));
    esp_reg_writel(qts, DR_REG_CNNT_SYS_BASE, S31_CNNT_SDMMC_CTRL_OFF, BIT(30));
    esp_reg_writel(qts, DR_REG_CNNT_SYS_BASE, S31_CNNT_SDMMC_CTRL_OFF, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_CLKDIV_OFF),
                    ==, 0);

    /* Enable global, CMD_DONE, DATA_OVER, and IDMAC TI/RI/NI interrupts */
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_INTMASK_OFF,
                   BIT(2) | BIT(3));
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_IDINTEN_OFF,
                   BIT(0) | BIT(1) | BIT(8));
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_CTRL_OFF,
                   BIT(4) | BIT(5));

    /* Initialize SD card: CMD0 -> CMD8 -> CMD55/ACMD41 -> CMD2 -> CMD3 -> CMD7 */
    g_assert_true((s31_sdmmc_cmd(qts, 0, 0) & BIT(2)) != 0);
    g_assert_true(s31_irq_pending(qts, S31_ETS_SDIO_HOST_INTR_SOURCE));
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_RINTSTS_OFF, 0xFFFFFFFF);
    g_assert_false(s31_irq_pending(qts, S31_ETS_SDIO_HOST_INTR_SOURCE));

    g_assert_cmphex(s31_sdmmc_cmd(qts, 8 | BIT(6), 0x1AA) & (BIT(2) | BIT(8)),
                    ==, BIT(2));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_RESP0_OFF) &
                    0xFF, ==, 0xAA);
    g_assert_cmphex(s31_sdmmc_cmd(qts, 55 | BIT(6), 0) & BIT(8), ==, 0);
    g_assert_cmphex(s31_sdmmc_cmd(qts, 41 | BIT(6), 0x40FF8000) & BIT(8), ==, 0);
    g_assert_cmphex(s31_sdmmc_cmd(qts, 2 | BIT(6) | BIT(7), 0) & BIT(8), ==, 0);
    g_assert_cmphex(s31_sdmmc_cmd(qts, 3 | BIT(6), 0) & BIT(8), ==, 0);
    uint32_t rca = esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_RESP0_OFF) &
                   0xFFFF0000U;
    g_assert_cmphex(s31_sdmmc_cmd(qts, 7 | BIT(6), rca) & BIT(8), ==, 0);

    /*
     * Write 8 KiB (2 x 4 KiB descriptors) using a 1-descriptor chain + PLDMND
     * refill to exercise IDMAC NI and multi-block auto-stop (CMD25 + CMD12).
     */
    const uint32_t ram = 0x2F020000;
    const uint32_t desc0 = ram;
    const uint32_t tx_buf = ram + 0x1000;
    const uint32_t rx_buf = ram + 0x4000;
    uint8_t tx_data[8192];
    uint8_t rx_data[8192];
    for (size_t i = 0; i < sizeof(tx_data); i++) {
        tx_data[i] = (uint8_t)((i * 37 + 13) & 0xFF);
    }
    qtest_memwrite(qts, tx_buf, tx_data, sizeof(tx_data));

    /* First 4 KiB batch (last=0, chained back to desc0) */
    qtest_writel(qts, desc0 + 0x00, BIT(31) | BIT(4) | BIT(3));
    qtest_writel(qts, desc0 + 0x04, 4096);
    qtest_writel(qts, desc0 + 0x08, tx_buf);
    qtest_writel(qts, desc0 + 0x0C, desc0);

    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_BLKSIZ_OFF, 512);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_BYTCNT_OFF,
                   sizeof(tx_data));
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_DBADDR_OFF, desc0);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_IDSTS_OFF, 0xFFFFFFFF);
    /* PLDMND before CMD must be a no-op */
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_PLDMND_OFF, 1);
    g_assert_true((qtest_readl(qts, desc0) & BIT(31)) != 0);

    /* CMD25: write multiple blocks with auto-stop (BIT(12)) */
    uint32_t st = s31_sdmmc_cmd(qts,
                                25 | BIT(6) | BIT(9) | BIT(10) | BIT(12), 0);
    g_assert_cmphex(st & (BIT(2) | BIT(3)), ==, BIT(2)); /* CMD_DONE, not DTO */
    g_assert_cmphex(qtest_readl(qts, desc0) & BIT(31), ==, 0);
    g_assert_true((esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_IDSTS_OFF) &
                   (BIT(0) | BIT(8))) == (BIT(0) | BIT(8))); /* TI | NI */
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_IDSTS_OFF, 0xFFFFFFFF);

    /* Refill desc0 with second 4 KiB (last=1) and resume via PLDMND */
    qtest_writel(qts, desc0 + 0x04, 4096);
    qtest_writel(qts, desc0 + 0x08, tx_buf + 4096);
    qtest_writel(qts, desc0 + 0x0C, 0);
    qtest_writel(qts, desc0 + 0x00, BIT(31) | BIT(4) | BIT(2));
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_PLDMND_OFF, 1);

    st = esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_RINTSTS_OFF);
    g_assert_true((st & (BIT(3) | BIT(14))) == (BIT(3) | BIT(14))); /* DTO|ACD */

    /* Read back 8 KiB via CMD18 with two chained descriptors */
    const uint32_t desc1 = ram + 0x10;
    qtest_writel(qts, desc0 + 0x00, BIT(31) | BIT(4) | BIT(3));
    qtest_writel(qts, desc0 + 0x04, 4096);
    qtest_writel(qts, desc0 + 0x08, rx_buf);
    qtest_writel(qts, desc0 + 0x0C, desc1);
    qtest_writel(qts, desc1 + 0x00, BIT(31) | BIT(4) | BIT(2));
    qtest_writel(qts, desc1 + 0x04, 4096);
    qtest_writel(qts, desc1 + 0x08, rx_buf + 4096);
    qtest_writel(qts, desc1 + 0x0C, 0);

    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_BYTCNT_OFF,
                   sizeof(rx_data));
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_DBADDR_OFF, desc0);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_IDSTS_OFF, 0xFFFFFFFF);
    /* PLDMND before CMD18 must NOT execute a stale write using CMD25's rw=1 */
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_PLDMND_OFF, 1);
    g_assert_true((qtest_readl(qts, desc0) & BIT(31)) != 0);

    st = s31_sdmmc_cmd(qts, 18 | BIT(6) | BIT(9) | BIT(12), 0);
    g_assert_true((st & (BIT(2) | BIT(3) | BIT(14))) ==
                  (BIT(2) | BIT(3) | BIT(14)));
    g_assert_true((esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_IDSTS_OFF) &
                   (BIT(1) | BIT(8))) == (BIT(1) | BIT(8))); /* RI | NI */

    qtest_memread(qts, rx_buf, rx_data, sizeof(rx_data));
    g_assert_cmpmem(rx_data, sizeof(rx_data), tx_data, sizeof(tx_data));

    qtest_quit(qts);
    unlink(img);
}

static void assert_s31_reset_defaults(QTestState *qts)
{
    /* CLIC / SCLIC */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CLIC_BASE, 0x00), ==, 0x00000000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CLIC_BASE, 0x04), ==, 0x08600030);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CLIC_BASE, 0x08), ==, 0x00000000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x00), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x04), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SCLIC_BASE, 0x08), ==, 0);

    /* HP_SYSTEM & HP_ALIVE_SYS */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_BASE, 0x000),
                    ==, 0x20250402);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_BASE, 0x1E8),
                    ==, 0x000FD7DA);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_ALIVE_SYS_BASE, 0x000),
                    ==, 0xFFFE0000);

    /* HP_SYS_CLKRST */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x008),
                    ==, 1);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x00C),
                    ==, 2);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x010),
                    ==, 1);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x01C),
                    ==, 3);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x020),
                    ==, 4);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x058),
                    ==, 0x00015555);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x118),
                    ==, 0x00000011);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x1FC),
                    ==, 0x02509110);

    /* CNNT_SYS */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CNNT_SYS_BASE, 0x000),
                    ==, 539298086U);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CNNT_SYS_BASE, 0x004),
                    ==, 38826240U);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CNNT_SYS_BASE,
                                  S31_CNNT_GMAC_CTRL0_OFF),
                    ==, BIT(12));

    /* CACHE */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CACHE_BASE, 0x08C), ==, BIT(2));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CACHE_BASE, 0x09C), ==, BIT(4));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CACHE_BASE, 0x0A0), ==, 0x1F);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_CACHE_BASE, 0x3FC),
                    ==, 0x02503310);

    /* SPI_MEM (flash SPI0) */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_FLASH_SPI0_BASE, 0x178),
                    ==, 0xFC000000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_FLASH_SPI0_BASE,
                                  S31_SPI_MMU_POWER_CTRL_OFF),
                    ==, 0x13200000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_FLASH_SPI0_BASE, 0x3FC),
                    ==, 38834224U);

    /* SDMMC */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, 0x014),
                    ==, 0xFFFFFF40);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_BLKSIZ_OFF),
                    ==, 512);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, S31_SDMMC_VERID_OFF),
                    ==, 0x5432270A);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, 0x070),
                    ==, 0x03444CC3);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_SDMMC_BASE, 0x078), ==, 3);

    /* EMAC MAC + DMA */
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_MAC_CFG_OFF),
                    ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, 0x034),
                    ==, 0x03E80000);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_HI_OFF),
                    ==, 0x8000FFFF);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_LO_OFF),
                    ==, 0xFFFFFFFF);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR1_HI_OFF),
                    ==, 0x0000FFFF);
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_BASE, S31_EMAC_PTP_TSCR_OFF),
                    ==, BIT(13));
    g_assert_cmphex(esp_reg_readl(qts, DR_REG_EMAC_DMA_BASE,
                                  S31_EMAC_DMA_BMR_OFF),
                    ==, 0x00020100);
}

static void test_s31_reset_defaults(void)
{
    QTestState *qts = qtest_init("-machine esp32s31");

    assert_s31_reset_defaults(qts);

    /* Dirty writable registers, then verify system reset restores defaults */
    esp_reg_writel(qts, DR_REG_CLIC_BASE, 0x00, 0x13);
    esp_reg_writel(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x008, 7);
    esp_reg_writel(qts, DR_REG_HP_SYS_CLKRST_BASE, 0x00C, 9);
    esp_reg_writel(qts, DR_REG_HP_ALIVE_SYS_BASE, 0x000, 0);
    esp_reg_writel(qts, DR_REG_CACHE_BASE, 0x0A0, 0);
    esp_reg_writel(qts, DR_REG_SDMMC_BASE, S31_SDMMC_BLKSIZ_OFF, 64);
    esp_reg_writel(qts, DR_REG_EMAC_BASE, S31_EMAC_ADDR0_LO_OFF, 0x11223344);
    esp_reg_writel(qts, DR_REG_EMAC_DMA_BASE, S31_EMAC_DMA_BMR_OFF, 0);

    esp_qtest_system_reset(qts);
    assert_s31_reset_defaults(qts);

    qtest_quit(qts);
}

static void register_esp32s31_tests(void)
{
    if (qtest_has_machine("esp32s31")) {
        qtest_add_func("/esp/esp32s31/reset-defaults",
                       test_s31_reset_defaults);
        qtest_add_func("/esp/esp32s31/spi-mmu-page-size",
                       test_s31_spi_mmu_page_size);
        qtest_add_func("/esp/esp32s31/intmatrix-status-and-reset",
                       test_s31_intmatrix_status_and_reset);
        qtest_add_func("/esp/esp32s31/crypto-reset-and-ecdsa-sw-key",
                       test_s31_crypto_reset_and_ecdsa_sw_key);
        qtest_add_func("/esp/esp32s31/efuse-program-and-read",
                       test_s31_efuse_program_and_read);
        qtest_add_func("/esp/esp32s31/timg0-rtccali-mux",
                       test_s31_timg0_rtccali_mux);
        qtest_add_func("/esp/esp32s31/emac-phy-and-filters",
                       test_s31_emac_phy_and_filters);
        qtest_add_func("/esp/esp32s31/emac-dma-loopback-and-ptp",
                       test_s31_emac_dma_loopback_and_ptp);
        qtest_add_func("/esp/esp32s31/psram-mspi1",
                       test_s31_psram_mspi1);
        qtest_add_func("/esp/esp32s31/sclic-delegation",
                       test_s31_sclic_delegation);
        qtest_add_func("/esp/esp32s31/spi1-irq-and-wel",
                       test_s31_spi1_irq_and_wel);
        qtest_add_func("/esp/esp32s31/sdmmc-dma-and-reset",
                       test_s31_sdmmc_dma_and_reset);
    }
}

ESP_QTEST_SUITE(register_esp32s31_tests)

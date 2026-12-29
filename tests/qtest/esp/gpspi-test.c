/*
 * QTests for GP-SPI (SPI2 / SPI3) with QSPI, GDMA, SCT, and interrupts across
 * all Espressif RISC-V and Xtensa SoCs using esp.gpspi.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/units.h"
#include "hw/ssi/esp_gpspi.h"
#include "hw/dma/esp_gdma.h"
#include "esp-qtest.h"

#include <glib/gstdio.h>

/* Flash opcodes (GigaDevice GD25Q32 / Winbond W25X16) */
#define FLASH_CMD_WRSR          0x01
#define FLASH_CMD_PP            0x02
#define FLASH_CMD_READ          0x03
#define FLASH_CMD_RDSR          0x05
#define FLASH_CMD_WREN          0x06
#define FLASH_CMD_FAST_READ     0x0B
#define FLASH_CMD_QPP           0x32
#define FLASH_CMD_DOR           0x3B
#define FLASH_CMD_QOR           0x6B
#define FLASH_CMD_RDID          0x9F
#define FLASH_CMD_DIOR          0xBB
#define FLASH_CMD_QIOR          0xEB

/* AXI GDMA register layout (ESP32-P4, ESP32-S31) */
#define AXI_GDMA_CHAN_SIZE      0x68
#define AXI_GDMA_OUT_START      (3 * AXI_GDMA_CHAN_SIZE)
#define AXI_GDMA_INT_RAW_OFF    0x00
#define AXI_GDMA_INT_CLR_OFF    0x0C
#define AXI_GDMA_CONF0_OFF      0x10
#define AXI_GDMA_LINK1_OFF      0x20
#define AXI_GDMA_LINK2_OFF      0x24
#define AXI_GDMA_SUC_EOF_OFF    0x2C
#define AXI_GDMA_PERI_SEL_OFF   0x44

#define AXI_GDMA_IN_START_BIT   BIT(2)
#define AXI_GDMA_OUT_START_BIT  BIT(1)

/* AHB GDMA v2 register layouts (C5/C61 global link_addr, H4 per-channel) */
#define AHB_GDMA_INT_SIZE       0x10
#define AHB_GDMA_C5_OUT_INT     0x30
#define AHB_GDMA_C5_CHAN_START  0x70
#define AHB_GDMA_C5_CHAN_SIZE   0xC0
#define AHB_GDMA_C5_OUT_OFF     0x60
#define AHB_GDMA_C5_IN_LINK_A   0x3AC
#define AHB_GDMA_C5_OUT_LINK_A  0x3B8

#define AHB_GDMA_H4_OUT_INT     0x50
#define AHB_GDMA_H4_CHAN_START  0x100
#define AHB_GDMA_H4_CHAN_SIZE   0x100
#define AHB_GDMA_H4_OUT_OFF     0x80

/* GDMA v1 register layouts (C3, C6, H2, S3) */
#define GDMA_V1_CHAN_START      0x70
#define GDMA_V1_CHAN_SIZE       0xC0
#define GDMA_V1_OUT_OFF         0x60
#define GDMA_V1_IN_START_BIT    BIT(22)
#define GDMA_V1_OUT_START_BIT   BIT(21)

#define DESC_OWNER              BIT(31)
#define DESC_EOF                BIT(30)
#define DESC_CFG(sz, len, eof) \
    (DESC_OWNER | ((eof) ? DESC_EOF : 0) | (((len) & 0xFFFU) << 12) | \
     ((sz) & 0xFFFU))

typedef enum {
    GPSPI_GDMA_AXI,
    GPSPI_GDMA_AHB_V2_GLOBAL,
    GPSPI_GDMA_AHB_V2_CHAN,
    GPSPI_GDMA_C3_V1,
    GPSPI_GDMA_C6_V1,
    GPSPI_GDMA_S3_V1,
} GpspiGdmaKind;

typedef enum {
    GPSPI_IRQ_CLIC,
    GPSPI_IRQ_STATUS,
} GpspiIrqKind;

typedef struct GpspiChip {
    const char *machine;
    uint32_t spi2_base;
    uint32_t spi3_base;
    uint32_t gdma_base;
    GpspiGdmaKind gdma_kind;
    uint32_t spi2_peri;
    uint32_t spi3_peri;
    uint32_t ram_base;
    uint32_t intmtx_base;
    GpspiIrqKind irq_kind;
    uint32_t clic_base;
    uint32_t int_status_off;
    uint32_t rst_base;
    uint32_t spi2_rst_reg;
    uint32_t spi2_rst_bit;
    uint32_t spi3_rst_reg;
    uint32_t spi3_rst_bit;
    int spi2_irq;
    int spi3_irq;
    bool c3_layout;
    uint32_t date;
} GpspiChip;

static const GpspiChip gpspi_chips[] = {
    {
        .machine = "esp32p4",
        .spi2_base = 0x500D0000,
        .spi3_base = 0x500D1000,
        .gdma_base = 0x5008A000,
        .gdma_kind = GPSPI_GDMA_AXI,
        .spi2_peri = 1,
        .spi3_peri = 2,
        .ram_base = 0x4FF20000,
        .intmtx_base = 0x500D6000,
        .irq_kind = GPSPI_IRQ_CLIC,
        .clic_base = 0x20800000,
        .rst_base = 0x500E6000,
        .spi2_rst_reg = 0x0C8,
        .spi2_rst_bit = BIT(7),
        .spi3_rst_reg = 0x0C8,
        .spi3_rst_bit = BIT(8),
        .spi2_irq = 25,
        .spi3_irq = 26,
        .date = ESP_GPSPI_P4_DATE,
    },
    {
        .machine = "esp32s31",
        .spi2_base = 0x2038F000,
        .spi3_base = 0x20390000,
        .gdma_base = 0x20348000,
        .gdma_kind = GPSPI_GDMA_AXI,
        .spi2_peri = 1,
        .spi3_peri = 2,
        .ram_base = 0x2F020000,
        .intmtx_base = 0x20585000,
        .irq_kind = GPSPI_IRQ_CLIC,
        .clic_base = 0x10800000,
        .rst_base = 0x20587000,
        .spi2_rst_reg = 0x06C,
        .spi2_rst_bit = BIT(2),
        .spi3_rst_reg = 0x070,
        .spi3_rst_bit = BIT(2),
        .spi2_irq = 4,
        .spi3_irq = 5,
        .date = ESP_GPSPI_S31_DATE,
    },
    {
        .machine = "esp32c3",
        .spi2_base = 0x60024000,
        .gdma_base = 0x6003F000,
        .gdma_kind = GPSPI_GDMA_C3_V1,
        .spi2_peri = 0,
        .ram_base = 0x3FC90000,
        .intmtx_base = 0x600C2000,
        .irq_kind = GPSPI_IRQ_STATUS,
        .int_status_off = 0x0F8,
        .rst_base = 0x600C0000,
        .spi2_rst_reg = 0x018,
        .spi2_rst_bit = BIT(6),
        .spi2_irq = 19,
        .c3_layout = true,
        .date = ESP_GPSPI_C3_DATE,
    },
    {
        .machine = "esp32c5",
        .spi2_base = 0x60081000,
        .gdma_base = 0x60080000,
        .gdma_kind = GPSPI_GDMA_AHB_V2_GLOBAL,
        .spi2_peri = 1,
        .ram_base = 0x40810000,
        .intmtx_base = 0x60010000,
        .irq_kind = GPSPI_IRQ_CLIC,
        .clic_base = 0x20800000,
        .rst_base = 0x60096000,
        .spi2_rst_reg = 0x0C4,
        .spi2_rst_bit = BIT(1),
        .spi2_irq = 77,
        .date = ESP_GPSPI_S31_DATE,
    },
    {
        .machine = "esp32c6",
        .spi2_base = 0x60081000,
        .gdma_base = 0x60080000,
        .gdma_kind = GPSPI_GDMA_C6_V1,
        .spi2_peri = 0,
        .ram_base = 0x40810000,
        .intmtx_base = 0x60010000,
        .irq_kind = GPSPI_IRQ_STATUS,
        .int_status_off = 0x134,
        .rst_base = 0x60096000,
        .spi2_rst_reg = 0x0C0,
        .spi2_rst_bit = BIT(1),
        .spi2_irq = 72,
        .date = ESP_GPSPI_C6_DATE,
    },
    {
        .machine = "esp32c61",
        .spi2_base = 0x60081000,
        .gdma_base = 0x60080000,
        .gdma_kind = GPSPI_GDMA_AHB_V2_GLOBAL,
        .spi2_peri = 1,
        .ram_base = 0x40810000,
        .intmtx_base = 0x60010000,
        .irq_kind = GPSPI_IRQ_CLIC,
        .clic_base = 0x20800000,
        .rst_base = 0x60096000,
        .spi2_rst_reg = 0x094,
        .spi2_rst_bit = BIT(1),
        .spi2_irq = 62,
        .date = ESP_GPSPI_S31_DATE,
    },
    {
        .machine = "esp32h2",
        .spi2_base = 0x60081000,
        .gdma_base = 0x60080000,
        .gdma_kind = GPSPI_GDMA_C6_V1,
        .spi2_peri = 0,
        .ram_base = 0x40810000,
        .intmtx_base = 0x60010000,
        .irq_kind = GPSPI_IRQ_STATUS,
        .int_status_off = 0x104,
        .rst_base = 0x60096000,
        .spi2_rst_reg = 0x0BC,
        .spi2_rst_bit = BIT(1),
        .spi2_irq = 59,
        .date = ESP_GPSPI_C6_DATE,
    },
    {
        .machine = "esp32h4",
        .spi2_base = 0x60010000,
        .spi3_base = 0x60011000,
        .gdma_base = 0x6001F000,
        .gdma_kind = GPSPI_GDMA_AHB_V2_CHAN,
        .spi2_peri = 1,
        .spi3_peri = 0,
        .ram_base = 0x40820000,
        .intmtx_base = 0x6009A000,
        .irq_kind = GPSPI_IRQ_CLIC,
        .clic_base = 0x20800000,
        .rst_base = 0x60094000,
        .spi2_rst_reg = 0x0C4,
        .spi2_rst_bit = BIT(1),
        .spi3_rst_reg = 0x19C,
        .spi3_rst_bit = BIT(1),
        .spi2_irq = 91,
        .spi3_irq = 92,
        .date = ESP_GPSPI_S31_DATE,
    },
    {
        .machine = "esp32s3",
        .spi2_base = 0x60024000,
        .spi3_base = 0x60025000,
        .gdma_base = 0x6003F000,
        .gdma_kind = GPSPI_GDMA_S3_V1,
        .spi2_peri = 0,
        .spi3_peri = 1,
        .ram_base = 0x3FC90000,
        .intmtx_base = 0x600C2000,
        .irq_kind = GPSPI_IRQ_STATUS,
        .int_status_off = 0x18C,
        .rst_base = 0x600C0000,
        .spi2_rst_reg = 0x020,
        .spi2_rst_bit = BIT(6),
        .spi3_rst_reg = 0x020,
        .spi3_rst_bit = BIT(16),
        .spi2_irq = 21,
        .spi3_irq = 22,
        .date = ESP_GPSPI_S3_DATE,
    },
};

static char *create_pattern_flash(size_t size, uint8_t seed)
{
    g_autofree uint8_t *buf = g_malloc(size);
    g_autoptr(GError) err = NULL;
    char *path = NULL;
    int fd;

    memset(buf, 0xFF, size);
    /* Populate first 16 KiB with deterministic non-0xFF pattern */
    for (size_t i = 0; i < 16 * KiB && i < size; i++) {
        buf[i] = (uint8_t)((i * 37 + seed) & 0xFF);
    }

    fd = g_file_open_tmp("esp-gpspi-flash-XXXXXX.bin", &path, &err);
    g_assert_no_error(err);
    g_assert_cmpint(qemu_write_full(fd, buf, size), ==, size);
    close(fd);
    return path;
}

static void gpspi_select_cs(QTestState *qts, uint32_t base, int cs,
                            bool keep_active)
{
    uint32_t misc = 0x3F & ~(1U << cs);
    if (keep_active) {
        misc |= R_GPSPI_MISC_CS_KEEP_ACTIVE_MASK;
    }
    esp_reg_writel(qts, base, A_GPSPI_MISC, misc);
}

static void gpspi_exec(QTestState *qts, uint32_t base)
{
    esp_reg_writel(qts, base, A_GPSPI_CMD, R_GPSPI_CMD_UPDATE_MASK);
    g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_CMD) &
                    R_GPSPI_CMD_UPDATE_MASK, ==, 0);
    esp_reg_writel(qts, base, A_GPSPI_CMD, R_GPSPI_CMD_USR_MASK);
    g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_CMD) &
                    R_GPSPI_CMD_USR_MASK, ==, 0);
}

static uint32_t gpspi_read_jedec_id(QTestState *qts, uint32_t base, int cs)
{
    gpspi_select_cs(qts, base, cs, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF, 0);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_RDID);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 23);
    gpspi_exec(qts, base);
    return esp_reg_readl(qts, base, A_GPSPI_W0) & 0xFFFFFFU;
}

static void gpspi_flash_wren(QTestState *qts, uint32_t base, int cs)
{
    gpspi_select_cs(qts, base, cs, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF, 0);
    esp_reg_writel(qts, base, A_GPSPI_USER, R_GPSPI_USER_USR_COMMAND_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_WREN);
    gpspi_exec(qts, base);
}

static void gpspi_flash_enable_quad(QTestState *qts, uint32_t base, int cs)
{
    /* GD25Q32 QE is bit 1 of Status Register 2 (written via 2-byte WRSR) */
    gpspi_flash_wren(qts, base, cs);
    gpspi_select_cs(qts, base, cs, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_MOSI_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_WRSR);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 15);
    esp_reg_writel(qts, base, A_GPSPI_W0, 0x00000200U);
    gpspi_exec(qts, base);
}

static void gdma_write_desc(QTestState *qts, uint32_t addr, uint32_t cfg,
                            uint32_t buf, uint32_t next)
{
    qtest_writel(qts, addr, cfg);
    qtest_writel(qts, addr + 4, buf);
    qtest_writel(qts, addr + 8, next);
}

static void gdma_start_out(QTestState *qts, const GpspiChip *c,
                           uint32_t chan, uint32_t peri, uint32_t desc)
{
    uint32_t ch_base;

    switch (c->gdma_kind) {
    case GPSPI_GDMA_AXI:
        ch_base = c->gdma_base + AXI_GDMA_OUT_START + chan * AXI_GDMA_CHAN_SIZE;
        esp_reg_writel(qts, ch_base, AXI_GDMA_INT_CLR_OFF, UINT32_MAX);
        esp_reg_writel(qts, ch_base, AXI_GDMA_CONF0_OFF, BIT(0));
        esp_reg_writel(qts, ch_base, AXI_GDMA_CONF0_OFF, BIT(2)); /* AUTO_WRBACK */
        esp_reg_writel(qts, ch_base, AXI_GDMA_PERI_SEL_OFF, peri);
        esp_reg_writel(qts, ch_base, AXI_GDMA_LINK2_OFF, desc);
        esp_reg_writel(qts, ch_base, AXI_GDMA_LINK1_OFF, AXI_GDMA_OUT_START_BIT);
        break;
    case GPSPI_GDMA_AHB_V2_GLOBAL:
        esp_reg_writel(qts, c->gdma_base,
                       AHB_GDMA_C5_OUT_INT + chan * AHB_GDMA_INT_SIZE + 0x0C,
                       UINT32_MAX);
        ch_base = c->gdma_base + AHB_GDMA_C5_CHAN_START +
                  chan * AHB_GDMA_C5_CHAN_SIZE + AHB_GDMA_C5_OUT_OFF;
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, BIT(2)); /* AUTO_WRBACK */
        esp_reg_writel(qts, ch_base, 0x30, peri);
        esp_reg_writel(qts, c->gdma_base, AHB_GDMA_C5_OUT_LINK_A + chan * 4,
                       desc);
        esp_reg_writel(qts, ch_base, 0x10, AXI_GDMA_OUT_START_BIT);
        break;
    case GPSPI_GDMA_AHB_V2_CHAN:
        esp_reg_writel(qts, c->gdma_base,
                       AHB_GDMA_H4_OUT_INT + chan * AHB_GDMA_INT_SIZE + 0x0C,
                       UINT32_MAX);
        ch_base = c->gdma_base + AHB_GDMA_H4_CHAN_START +
                  chan * AHB_GDMA_H4_CHAN_SIZE + AHB_GDMA_H4_OUT_OFF;
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, BIT(2)); /* AUTO_WRBACK */
        esp_reg_writel(qts, ch_base, 0x38, peri);
        esp_reg_writel(qts, ch_base, 0x14, desc);
        esp_reg_writel(qts, ch_base, 0x10, AXI_GDMA_OUT_START_BIT);
        break;
    case GPSPI_GDMA_C3_V1:
        esp_reg_writel(qts, c->gdma_base, chan * AHB_GDMA_INT_SIZE + 0x0C,
                       UINT32_MAX);
        ch_base = c->gdma_base + GDMA_V1_CHAN_START +
                  chan * GDMA_V1_CHAN_SIZE + GDMA_V1_OUT_OFF;
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, BIT(2)); /* AUTO_WRBACK */
        esp_reg_writel(qts, ch_base, 0x30, peri);
        esp_reg_writel(qts, ch_base, 0x10,
                       (desc & 0xFFFFFU) | GDMA_V1_OUT_START_BIT);
        break;
    case GPSPI_GDMA_C6_V1:
        esp_reg_writel(qts, c->gdma_base,
                       AHB_GDMA_C5_OUT_INT + chan * AHB_GDMA_INT_SIZE + 0x0C,
                       UINT32_MAX);
        ch_base = c->gdma_base + GDMA_V1_CHAN_START +
                  chan * GDMA_V1_CHAN_SIZE + GDMA_V1_OUT_OFF;
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, BIT(2)); /* AUTO_WRBACK */
        esp_reg_writel(qts, ch_base, 0x30, peri);
        esp_reg_writel(qts, ch_base, 0x10,
                       (desc & 0xFFFFFU) | GDMA_V1_OUT_START_BIT);
        break;
    case GPSPI_GDMA_S3_V1:
        ch_base = c->gdma_base + chan * GDMA_V1_CHAN_SIZE + GDMA_V1_OUT_OFF;
        esp_reg_writel(qts, ch_base, 0x14, UINT32_MAX);
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, BIT(2)); /* AUTO_WRBACK */
        esp_reg_writel(qts, ch_base, 0x48, peri);
        esp_reg_writel(qts, ch_base, 0x20,
                       (desc & 0xFFFFFU) | GDMA_V1_OUT_START_BIT);
        break;
    }
}

static void gdma_start_in(QTestState *qts, const GpspiChip *c,
                          uint32_t chan, uint32_t peri, uint32_t desc)
{
    uint32_t ch_base;

    switch (c->gdma_kind) {
    case GPSPI_GDMA_AXI:
        ch_base = c->gdma_base + chan * AXI_GDMA_CHAN_SIZE;
        esp_reg_writel(qts, ch_base, AXI_GDMA_INT_CLR_OFF, UINT32_MAX);
        esp_reg_writel(qts, ch_base, AXI_GDMA_CONF0_OFF, BIT(0));
        esp_reg_writel(qts, ch_base, AXI_GDMA_CONF0_OFF, 0);
        esp_reg_writel(qts, ch_base, AXI_GDMA_PERI_SEL_OFF, peri);
        esp_reg_writel(qts, ch_base, AXI_GDMA_LINK2_OFF, desc);
        esp_reg_writel(qts, ch_base, AXI_GDMA_LINK1_OFF, AXI_GDMA_IN_START_BIT);
        break;
    case GPSPI_GDMA_AHB_V2_GLOBAL:
        esp_reg_writel(qts, c->gdma_base, chan * AHB_GDMA_INT_SIZE + 0x0C,
                       UINT32_MAX);
        ch_base = c->gdma_base + AHB_GDMA_C5_CHAN_START +
                  chan * AHB_GDMA_C5_CHAN_SIZE;
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, 0);
        esp_reg_writel(qts, ch_base, 0x30, peri);
        esp_reg_writel(qts, c->gdma_base, AHB_GDMA_C5_IN_LINK_A + chan * 4,
                       desc);
        esp_reg_writel(qts, ch_base, 0x10, AXI_GDMA_IN_START_BIT);
        break;
    case GPSPI_GDMA_AHB_V2_CHAN:
        esp_reg_writel(qts, c->gdma_base, chan * AHB_GDMA_INT_SIZE + 0x0C,
                       UINT32_MAX);
        ch_base = c->gdma_base + AHB_GDMA_H4_CHAN_START +
                  chan * AHB_GDMA_H4_CHAN_SIZE;
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, 0);
        esp_reg_writel(qts, ch_base, 0x38, peri);
        esp_reg_writel(qts, ch_base, 0x14, desc);
        esp_reg_writel(qts, ch_base, 0x10, AXI_GDMA_IN_START_BIT);
        break;
    case GPSPI_GDMA_C3_V1:
    case GPSPI_GDMA_C6_V1:
        esp_reg_writel(qts, c->gdma_base, chan * AHB_GDMA_INT_SIZE + 0x0C,
                       UINT32_MAX);
        ch_base = c->gdma_base + GDMA_V1_CHAN_START + chan * GDMA_V1_CHAN_SIZE;
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, 0);
        esp_reg_writel(qts, ch_base, 0x30, peri);
        esp_reg_writel(qts, ch_base, 0x10,
                       (desc & 0xFFFFFU) | GDMA_V1_IN_START_BIT);
        break;
    case GPSPI_GDMA_S3_V1:
        ch_base = c->gdma_base + chan * GDMA_V1_CHAN_SIZE;
        esp_reg_writel(qts, ch_base, 0x14, UINT32_MAX);
        esp_reg_writel(qts, ch_base, 0x00, BIT(0));
        esp_reg_writel(qts, ch_base, 0x00, 0);
        esp_reg_writel(qts, ch_base, 0x48, peri);
        esp_reg_writel(qts, ch_base, 0x20,
                       (desc & 0xFFFFFU) | GDMA_V1_IN_START_BIT);
        break;
    }
}

static uint32_t gdma_out_suc_eof(QTestState *qts, const GpspiChip *c,
                                 uint32_t chan)
{
    switch (c->gdma_kind) {
    case GPSPI_GDMA_AXI:
        return esp_reg_readl(qts, c->gdma_base + AXI_GDMA_OUT_START +
                             chan * AXI_GDMA_CHAN_SIZE, AXI_GDMA_SUC_EOF_OFF);
    case GPSPI_GDMA_AHB_V2_GLOBAL:
        return esp_reg_readl(qts, c->gdma_base + AHB_GDMA_C5_CHAN_START +
                             chan * AHB_GDMA_C5_CHAN_SIZE + AHB_GDMA_C5_OUT_OFF,
                             0x18);
    case GPSPI_GDMA_AHB_V2_CHAN:
        return esp_reg_readl(qts, c->gdma_base + AHB_GDMA_H4_CHAN_START +
                             chan * AHB_GDMA_H4_CHAN_SIZE + AHB_GDMA_H4_OUT_OFF,
                             0x1C);
    case GPSPI_GDMA_C3_V1:
    case GPSPI_GDMA_C6_V1:
        return esp_reg_readl(qts, c->gdma_base + GDMA_V1_CHAN_START +
                             chan * GDMA_V1_CHAN_SIZE + GDMA_V1_OUT_OFF, 0x18);
    case GPSPI_GDMA_S3_V1:
        return esp_reg_readl(qts, c->gdma_base + chan * GDMA_V1_CHAN_SIZE +
                             GDMA_V1_OUT_OFF, 0x28);
    }
    g_assert_not_reached();
}

static uint32_t gdma_in_int_raw(QTestState *qts, const GpspiChip *c,
                                uint32_t chan)
{
    switch (c->gdma_kind) {
    case GPSPI_GDMA_AXI:
        return esp_reg_readl(qts, c->gdma_base + chan * AXI_GDMA_CHAN_SIZE,
                             AXI_GDMA_INT_RAW_OFF);
    case GPSPI_GDMA_AHB_V2_GLOBAL:
    case GPSPI_GDMA_AHB_V2_CHAN:
    case GPSPI_GDMA_C3_V1:
    case GPSPI_GDMA_C6_V1:
        return esp_reg_readl(qts, c->gdma_base, chan * AHB_GDMA_INT_SIZE);
    case GPSPI_GDMA_S3_V1:
        return esp_reg_readl(qts, c->gdma_base + chan * GDMA_V1_CHAN_SIZE,
                             0x08);
    }
    g_assert_not_reached();
}

static void test_gpspi_cpu_and_cs(const void *data)
{
    const GpspiChip *c = data;
    g_autofree char *img2_cs0 = create_pattern_flash(4 * MiB, 0x11);
    g_autofree char *img2_cs1 = create_pattern_flash(2 * MiB, 0x22);
    g_autofree char *img3_cs0 = c->spi3_base
        ? create_pattern_flash(4 * MiB, 0x33) : NULL;
    QTestState *qts;

    if (c->spi3_base) {
        qts = qtest_initf(
            "-machine %s "
            "-drive id=f20,file=%s,if=none,format=raw "
            "-device gd25q32,bus=spi2,cs=0,drive=f20 "
            "-drive id=f21,file=%s,if=none,format=raw "
            "-device w25x16,bus=spi2,cs=1,drive=f21 "
            "-drive id=f30,file=%s,if=none,format=raw "
            "-device gd25q32,bus=spi3,cs=0,drive=f30",
            c->machine, img2_cs0, img2_cs1, img3_cs0);
    } else {
        qts = qtest_initf(
            "-machine %s "
            "-drive id=f20,file=%s,if=none,format=raw "
            "-device gd25q32,bus=spi2,cs=0,drive=f20 "
            "-drive id=f21,file=%s,if=none,format=raw "
            "-device w25x16,bus=spi2,cs=1,drive=f21",
            c->machine, img2_cs0, img2_cs1);
    }
    g_unlink(img2_cs0);
    g_unlink(img2_cs1);
    if (img3_cs0) {
        g_unlink(img3_cs0);
    }

    /* Verify SPI_DATE register on SPI2 (and SPI3 where present) */
    g_assert_cmphex(esp_reg_readl(qts, c->spi2_base, A_GPSPI_DATE), ==,
                    c->date);
    if (c->spi3_base) {
        g_assert_cmphex(esp_reg_readl(qts, c->spi3_base, A_GPSPI_DATE), ==,
                        c->date);
    }

    /* Independent CS lines on SPI2 and separate bus on SPI3 */
    g_assert_cmphex(gpspi_read_jedec_id(qts, c->spi2_base, 0), ==, 0x1640C8);
    g_assert_cmphex(gpspi_read_jedec_id(qts, c->spi2_base, 1), ==, 0x1530EF);
    if (c->spi3_base) {
        g_assert_cmphex(gpspi_read_jedec_id(qts, c->spi3_base, 0), ==,
                        0x1640C8);
    }

    /* Page program 16 bytes at 0x004000 (erased 0xFF area) on SPI2 CS0 */
    const uint32_t prog_addr = 0x004000;
    const uint32_t payload[4] = {
        0x11223344, 0x55667788, 0x99AABBCC, 0xDDEEFF00
    };
    gpspi_flash_wren(qts, c->spi2_base, 0);
    gpspi_select_cs(qts, c->spi2_base, 0, false);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_ADDR, prog_addr << 8);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK |
                   R_GPSPI_USER_USR_ADDR_MASK |
                   R_GPSPI_USER_USR_MOSI_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER1,
                   FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23));
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_PP);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_MS_DLEN, 16 * 8 - 1);
    for (int i = 0; i < 4; i++) {
        esp_reg_writel(qts, c->spi2_base, A_GPSPI_W0 + i * 4, payload[i]);
    }
    /* Trigger USR via byte write to byte 3 of CMD (sub-word MMIO test) */
    qtest_writeb(qts, c->spi2_base + A_GPSPI_CMD + 3, 1);

    /* Read back into highpart buffer (W8..W11) */
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK |
                   R_GPSPI_USER_USR_ADDR_MASK |
                   R_GPSPI_USER_USR_MISO_MASK |
                   R_GPSPI_USER_USR_MISO_HIGHPART_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_READ);
    gpspi_exec(qts, c->spi2_base);
    for (int i = 0; i < 4; i++) {
        g_assert_cmphex(esp_reg_readl(qts, c->spi2_base,
                                      A_GPSPI_W0 + (8 + i) * 4),
                        ==, payload[i]);
    }

    /*
     * CS_KEEP_ACTIVE split transaction (as used by esp_lcd_panel_io_spi):
     *   1. Send READ + 24-bit addr with CS_KEEP_ACTIVE = 1
     *   2. Issue UPDATE + data-only MISO transaction with CS_KEEP_ACTIVE = 0
     */
    gpspi_select_cs(qts, c->spi2_base, 0, true);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_ADDR, prog_addr << 8);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_ADDR_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER1,
                   FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23));
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_READ);
    gpspi_exec(qts, c->spi2_base);

    /* Clear W0..W3 before second half */
    for (int i = 0; i < 4; i++) {
        esp_reg_writel(qts, c->spi2_base, A_GPSPI_W0 + i * 4, 0);
    }
    gpspi_select_cs(qts, c->spi2_base, 0, false);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER, R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_MS_DLEN, 16 * 8 - 1);
    gpspi_exec(qts, c->spi2_base);
    for (int i = 0; i < 4; i++) {
        g_assert_cmphex(esp_reg_readl(qts, c->spi2_base, A_GPSPI_W0 + i * 4),
                        ==, payload[i]);
    }

    /* Verify full-duplex (DOUTDIN=1) transfer returning RDID on bytes 1..3 */
    gpspi_select_cs(qts, c->spi2_base, 0, false);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER,
                   R_GPSPI_USER_DOUTDIN_MASK |
                   R_GPSPI_USER_USR_MOSI_MASK |
                   R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_MS_DLEN, 31);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_W0, FLASH_CMD_RDID);
    gpspi_exec(qts, c->spi2_base);
    g_assert_cmphex(esp_reg_readl(qts, c->spi2_base, A_GPSPI_W0) >> 8, ==,
                    0x1640C8);

    /* Verify LSB-first bit reversal on TX command and RX data */
    const uint32_t lsb_ctrl = c->c3_layout
        ? (R_GPSPI_CTRL_D_POL_MASK |
           R_GPSPI_CTRL_C3_WR_BIT_ORDER_MASK |
           R_GPSPI_CTRL_C3_RD_BIT_ORDER_MASK)
        : (R_GPSPI_CTRL_D_POL_MASK |
           FIELD_DP32(0, GPSPI_CTRL, WR_BIT_ORDER, 1) |
           FIELD_DP32(0, GPSPI_CTRL, RD_BIT_ORDER, 1));
    gpspi_select_cs(qts, c->spi2_base, 0, false);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_CTRL, lsb_ctrl);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) | 0xF9U);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_MS_DLEN, 23);
    gpspi_exec(qts, c->spi2_base);
    g_assert_cmphex(esp_reg_readl(qts, c->spi2_base, A_GPSPI_W0) & 0xFFFFFFU,
                    ==, 0x680213);

    qtest_quit(qts);
}

static uint32_t expected_pattern_word(uint32_t off, uint8_t seed)
{
    uint32_t w = 0;
    for (int i = 0; i < 4; i++) {
        w |= (uint32_t)((uint8_t)(((off + i) * 37 + seed) & 0xFF)) << (i * 8);
    }
    return w;
}

static void test_gpspi_qspi_modes(const void *data)
{
    const GpspiChip *c = data;
    const uint8_t seed = 0x5A;
    g_autofree char *img = create_pattern_flash(4 * MiB, seed);

    QTestState *qts = qtest_initf(
        "-machine %s "
        "-drive id=fq,file=%s,if=none,format=raw "
        "-device gd25q32,bus=spi2,cs=0,drive=fq",
        c->machine, img);
    g_unlink(img);

    const uint32_t base = c->spi2_base;
    const uint32_t read_off = 0x001020;
    const uint32_t expect0 = expected_pattern_word(read_off, seed);
    const uint32_t expect1 = expected_pattern_word(read_off + 4, seed);

    /* Enable QE bit on GD25Q32 so 0x6B, 0xEB, and 0x32 work */
    gpspi_flash_enable_quad(qts, base, 0);

    struct {
        uint8_t cmd;
        uint32_t ctrl;
        uint32_t dummy_cycles;
    } read_modes[] = {
        /* 1-line Fast Read: 8 dummy cycles on 1 line = 1 dummy byte */
        { FLASH_CMD_FAST_READ, R_GPSPI_CTRL_D_POL_MASK, 8 },
        /* Dual Output Read (0x3B): 1-line addr/dummy, 2-line data */
        { FLASH_CMD_DOR, R_GPSPI_CTRL_D_POL_MASK | R_GPSPI_CTRL_FREAD_DUAL_MASK,
          8 },
        /* Dual I/O Read (0xBB): 2-line addr, 4 dummy cycles (1B), 2-line */
        { FLASH_CMD_DIOR, R_GPSPI_CTRL_D_POL_MASK |
          R_GPSPI_CTRL_FADDR_DUAL_MASK | R_GPSPI_CTRL_FREAD_DUAL_MASK, 4 },
        /* Quad Output Read (0x6B): 1-line addr/dummy, 4-line data */
        { FLASH_CMD_QOR, R_GPSPI_CTRL_D_POL_MASK | R_GPSPI_CTRL_FREAD_QUAD_MASK,
          8 },
        /* Quad I/O Read (0xEB): 4-line addr, 6 dummy cycles (3B), 4-line */
        { FLASH_CMD_QIOR, R_GPSPI_CTRL_D_POL_MASK |
          R_GPSPI_CTRL_FADDR_QUAD_MASK | R_GPSPI_CTRL_FREAD_QUAD_MASK, 6 },
    };

    for (size_t i = 0; i < ARRAY_SIZE(read_modes); i++) {
        esp_reg_writel(qts, base, A_GPSPI_W0, 0);
        esp_reg_writel(qts, base, A_GPSPI_W0 + 4, 0);
        gpspi_select_cs(qts, base, 0, false);
        esp_reg_writel(qts, base, A_GPSPI_CTRL, read_modes[i].ctrl);
        esp_reg_writel(qts, base, A_GPSPI_ADDR, read_off << 8);
        esp_reg_writel(qts, base, A_GPSPI_USER,
                       R_GPSPI_USER_USR_COMMAND_MASK |
                       R_GPSPI_USER_USR_ADDR_MASK |
                       R_GPSPI_USER_USR_DUMMY_MASK |
                       R_GPSPI_USER_USR_MISO_MASK);
        esp_reg_writel(qts, base, A_GPSPI_USER1,
                       FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23) |
                       FIELD_DP32(0, GPSPI_USER1, USR_DUMMY_CYCLELEN,
                                  read_modes[i].dummy_cycles - 1));
        esp_reg_writel(qts, base, A_GPSPI_USER2,
                       FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                       read_modes[i].cmd);
        esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 63);
        gpspi_exec(qts, base);

        g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_W0), ==, expect0);
        g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_W0 + 4), ==, expect1);
    }

    /* Quad Page Program (0x32, FWRITE_QUAD=1) at erased offset 0x005000 */
    const uint32_t qpp_off = 0x005000;
    const uint32_t qword0 = 0xCAFEBABE, qword1 = 0x12345678;
    gpspi_flash_wren(qts, base, 0);
    gpspi_select_cs(qts, base, 0, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_ADDR, qpp_off << 8);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK |
                   R_GPSPI_USER_USR_ADDR_MASK |
                   R_GPSPI_USER_USR_MOSI_MASK |
                   R_GPSPI_USER_FWRITE_QUAD_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER1,
                   FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23));
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_QPP);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 63);
    esp_reg_writel(qts, base, A_GPSPI_W0, qword0);
    esp_reg_writel(qts, base, A_GPSPI_W0 + 4, qword1);
    gpspi_exec(qts, base);

    /* Verify QPP payload using QIO Read (0xEB) */
    esp_reg_writel(qts, base, A_GPSPI_W0, 0);
    esp_reg_writel(qts, base, A_GPSPI_W0 + 4, 0);
    esp_reg_writel(qts, base, A_GPSPI_CTRL,
                   R_GPSPI_CTRL_D_POL_MASK |
                   R_GPSPI_CTRL_FADDR_QUAD_MASK |
                   R_GPSPI_CTRL_FREAD_QUAD_MASK);
    esp_reg_writel(qts, base, A_GPSPI_ADDR, qpp_off << 8);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK |
                   R_GPSPI_USER_USR_ADDR_MASK |
                   R_GPSPI_USER_USR_DUMMY_MASK |
                   R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER1,
                   FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23) |
                   FIELD_DP32(0, GPSPI_USER1, USR_DUMMY_CYCLELEN, 5));
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                   FLASH_CMD_QIOR);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 63);
    gpspi_exec(qts, base);
    g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_W0), ==, qword0);
    g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_W0 + 4), ==, qword1);

    qtest_quit(qts);
}

static void test_gpspi_gdma_and_concurrent(const void *data)
{
    const GpspiChip *c = data;
    g_autofree char *img2 = create_pattern_flash(4 * MiB, 0x10);
    g_autofree char *img3 = c->spi3_base
        ? create_pattern_flash(4 * MiB, 0x20) : NULL;
    QTestState *qts;

    if (c->spi3_base) {
        qts = qtest_initf(
            "-machine %s "
            "-drive id=fd2,file=%s,if=none,format=raw "
            "-device gd25q32,bus=spi2,cs=0,drive=fd2 "
            "-drive id=fd3,file=%s,if=none,format=raw "
            "-device gd25q32,bus=spi3,cs=0,drive=fd3",
            c->machine, img2, img3);
    } else {
        qts = qtest_initf(
            "-machine %s "
            "-drive id=fd2,file=%s,if=none,format=raw "
            "-device gd25q32,bus=spi2,cs=0,drive=fd2",
            c->machine, img2);
    }
    g_unlink(img2);
    if (img3) {
        g_unlink(img3);
    }

    const uint32_t ram = c->ram_base;
    const uint32_t tx2_desc0 = ram + 0x000, tx2_desc1 = ram + 0x010;
    const uint32_t rx2_desc0 = ram + 0x020, rx2_desc1 = ram + 0x030;
    const uint32_t tx3_desc0 = ram + 0x040, rx3_desc0 = ram + 0x050;
    const uint32_t tx2_buf = ram + 0x100, rx2_buf = ram + 0x300;
    const uint32_t tx3_buf = ram + 0x500, rx3_buf = ram + 0x700;
    /* Use channel 1 on SPI2-only targets to also exercise non-zero channels */
    const uint32_t spi2_chan = c->spi3_base ? 0 : 1;

    uint8_t pat2[256], pat3[256], got2[256], got3[256];
    for (int i = 0; i < 256; i++) {
        pat2[i] = (uint8_t)(i ^ 0xA5);
        pat3[i] = (uint8_t)((255 - i) ^ 0x3C);
    }
    qtest_memwrite(qts, tx2_buf, pat2, 256);
    if (c->spi3_base) {
        qtest_memwrite(qts, tx3_buf, pat3, 256);
    }

    /*
     * Program 256 bytes on SPI2 (2 chained TX descriptors), plus 256 bytes
     * concurrently on SPI3 where present to verify PERI_SEL + START routing.
     */
    gpspi_flash_wren(qts, c->spi2_base, 0);
    gdma_write_desc(qts, tx2_desc0, DESC_CFG(128, 128, false),
                    tx2_buf, tx2_desc1);
    gdma_write_desc(qts, tx2_desc1, DESC_CFG(128, 128, true),
                    tx2_buf + 128, 0);
    gdma_start_out(qts, c, spi2_chan, c->spi2_peri, tx2_desc0);

    if (c->spi3_base) {
        gpspi_flash_wren(qts, c->spi3_base, 0);
        gdma_write_desc(qts, tx3_desc0, DESC_CFG(256, 256, true),
                        tx3_buf, 0);
        gdma_start_out(qts, c, 1, c->spi3_peri, tx3_desc0);
    }

    /* Fire SPI3 first (if present) even though channel 0 (SPI2) is armed */
    const uint32_t page_off = 0x006000;
    const uint32_t bases[2] = { c->spi3_base, c->spi2_base };
    for (int k = 0; k < 2; k++) {
        uint32_t b = bases[k];
        if (!b) {
            continue;
        }
        gpspi_select_cs(qts, b, 0, false);
        esp_reg_writel(qts, b, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
        esp_reg_writel(qts, b, A_GPSPI_ADDR, page_off << 8);
        esp_reg_writel(qts, b, A_GPSPI_USER,
                       R_GPSPI_USER_USR_COMMAND_MASK |
                       R_GPSPI_USER_USR_ADDR_MASK |
                       R_GPSPI_USER_USR_MOSI_MASK);
        esp_reg_writel(qts, b, A_GPSPI_USER1,
                       FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23));
        esp_reg_writel(qts, b, A_GPSPI_USER2,
                       FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                       FLASH_CMD_PP);
        esp_reg_writel(qts, b, A_GPSPI_MS_DLEN, 256 * 8 - 1);
        esp_reg_writel(qts, b, A_GPSPI_DMA_CONF,
                       R_GPSPI_DMA_CONF_DMA_TX_ENA_MASK);
        gpspi_exec(qts, b);
    }

    /* Check TX GDMA descriptor writeback and EOF status on SPI2 channel */
    g_assert_cmphex(qtest_readl(qts, tx2_desc1) & DESC_OWNER, ==, 0);
    g_assert_cmphex(gdma_out_suc_eof(qts, c, spi2_chan), ==, tx2_desc1);

    /* Read back via GDMA RX (2 chained descriptors on SPI2, 1 on SPI3) */
    gdma_write_desc(qts, rx2_desc0, DESC_OWNER | 128, rx2_buf, rx2_desc1);
    gdma_write_desc(qts, rx2_desc1, DESC_OWNER | 128, rx2_buf + 128, 0);
    gdma_start_in(qts, c, spi2_chan, c->spi2_peri, rx2_desc0);

    if (c->spi3_base) {
        gdma_write_desc(qts, rx3_desc0, DESC_OWNER | 256, rx3_buf, 0);
        gdma_start_in(qts, c, 1, c->spi3_peri, rx3_desc0);
    }

    for (int k = 0; k < 2; k++) {
        uint32_t b = bases[k];
        if (!b) {
            continue;
        }
        gpspi_select_cs(qts, b, 0, false);
        esp_reg_writel(qts, b, A_GPSPI_ADDR, page_off << 8);
        esp_reg_writel(qts, b, A_GPSPI_USER,
                       R_GPSPI_USER_USR_COMMAND_MASK |
                       R_GPSPI_USER_USR_ADDR_MASK |
                       R_GPSPI_USER_USR_MISO_MASK);
        esp_reg_writel(qts, b, A_GPSPI_USER2,
                       FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                       FLASH_CMD_READ);
        esp_reg_writel(qts, b, A_GPSPI_MS_DLEN, 256 * 8 - 1);
        esp_reg_writel(qts, b, A_GPSPI_DMA_CONF,
                       R_GPSPI_DMA_CONF_DMA_RX_ENA_MASK);
        gpspi_exec(qts, b);
    }

    qtest_memread(qts, rx2_buf, got2, 256);
    g_assert_cmpmem(got2, 256, pat2, 256);
    if (c->spi3_base) {
        qtest_memread(qts, rx3_buf, got3, 256);
        g_assert_cmpmem(got3, 256, pat3, 256);
    }

    /* Verify RX descriptor length, owner=0, suc_eof=1, and IN_SUC_EOF */
    uint32_t dw0 = qtest_readl(qts, rx2_desc1);
    g_assert_cmphex(dw0 & DESC_OWNER, ==, 0);
    g_assert_cmphex(dw0 & DESC_EOF, ==, DESC_EOF);
    g_assert_cmpuint((dw0 >> 12) & 0xFFF, ==, 128);
    g_assert_cmphex(gdma_in_int_raw(qts, c, spi2_chan) &
                    (R_GDMA_INTERRUPT_IN_DONE_MASK |
                     R_GDMA_INTERRUPT_IN_SUC_EOF_MASK),
                    ==, R_GDMA_INTERRUPT_IN_DONE_MASK |
                    R_GDMA_INTERRUPT_IN_SUC_EOF_MASK);

    /* DMA_TX_ENA with no started GDMA channel raises DMA_OUTFIFO_EMPTY_ERR */
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_DMA_INT_CLR, GPSPI_INT_ALL_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_USER, R_GPSPI_USER_USR_MOSI_MASK);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_MS_DLEN, 31);
    esp_reg_writel(qts, c->spi2_base, A_GPSPI_DMA_CONF,
                   R_GPSPI_DMA_CONF_DMA_TX_ENA_MASK);
    gpspi_exec(qts, c->spi2_base);
    g_assert_true((esp_reg_readl(qts, c->spi2_base, A_GPSPI_DMA_INT_RAW) &
                   GPSPI_INT_DMA_OUTFIFO_EMPTY_ERR) != 0);

    /*
     * On ESP32-P4, IDF places GDMA descriptors in the non-cacheable SRAM alias
     * (+0x40000000). Verify 32-bit LINK2 addressing against the alias.
     */
    if (g_str_equal(c->machine, "esp32p4")) {
        const uint32_t nc_desc = rx3_desc0 + 0x40000000U;
        const uint32_t nc_buf = rx3_buf + 0x40000000U;
        uint8_t nc_got[64] = { 0 };

        qtest_memwrite(qts, nc_buf, nc_got, 64);
        gdma_write_desc(qts, nc_desc, DESC_OWNER | 64, nc_buf, 0);
        gdma_start_in(qts, c, 1, c->spi3_peri, nc_desc);
        gpspi_select_cs(qts, c->spi3_base, 0, false);
        esp_reg_writel(qts, c->spi3_base, A_GPSPI_ADDR, page_off << 8);
        esp_reg_writel(qts, c->spi3_base, A_GPSPI_USER,
                       R_GPSPI_USER_USR_COMMAND_MASK |
                       R_GPSPI_USER_USR_ADDR_MASK |
                       R_GPSPI_USER_USR_MISO_MASK);
        esp_reg_writel(qts, c->spi3_base, A_GPSPI_USER2,
                       FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
                       FLASH_CMD_READ);
        esp_reg_writel(qts, c->spi3_base, A_GPSPI_MS_DLEN, 64 * 8 - 1);
        esp_reg_writel(qts, c->spi3_base, A_GPSPI_DMA_CONF,
                       R_GPSPI_DMA_CONF_DMA_RX_ENA_MASK);
        gpspi_exec(qts, c->spi3_base);
        qtest_memread(qts, rx3_buf, nc_got, 64);
        g_assert_cmpmem(nc_got, 64, pat3, 64);
    }

    qtest_quit(qts);
}

static void test_gpspi_sct(const void *data)
{
    const GpspiChip *c = data;
    const uint8_t seed = 0x77;
    g_autofree char *img = create_pattern_flash(4 * MiB, seed);

    QTestState *qts = qtest_initf(
        "-machine %s "
        "-drive id=fsct,file=%s,if=none,format=raw "
        "-device gd25q32,bus=spi2,cs=0,drive=fsct",
        c->machine, img);
    g_unlink(img);

    const uint32_t base = c->spi2_base;
    const uint32_t ram = c->ram_base;
    const uint32_t conf0_addr = ram + 0x100;
    const uint32_t conf1_addr = ram + 0x140;
    const uint32_t tx_d0 = ram + 0x000, tx_d1 = ram + 0x010;
    const uint32_t rx_d0 = ram + 0x020;
    const uint32_t rx_buf = ram + 0x400;
    const uint32_t flash_off = 0x002000;

    /*
     * Two-segment SCT read of 128 bytes across CS_KEEP_ACTIVE:
     *   Segment 0: READ(0x03) + addr 0x002000 + 64B RX, USR_CONF_NXT = 1
     *   Segment 1: data-only 64B RX continuation, USR_CONF_NXT = 0
     */
    uint32_t conf0[15] = {
        [0]  = (2U << 28) | 0x7FFFU,                 /* magic=2, bitmap */
        [1]  = flash_off << 8,                        /* ADDR */
        [2]  = R_GPSPI_CTRL_D_POL_MASK,               /* CTRL */
        [3]  = 0x80003043U,                           /* CLOCK */
        [4]  = R_GPSPI_USER_USR_COMMAND_MASK |        /* USER */
               R_GPSPI_USER_USR_ADDR_MASK |
               R_GPSPI_USER_USR_MISO_MASK |
               R_GPSPI_USER_USR_CONF_NXT_MASK,
        [5]  = FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23), /* USER1 */
        [6]  = FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
               FLASH_CMD_READ,                        /* USER2 */
        [7]  = 64 * 8 - 1,                            /* MS_DLEN */
        [8]  = 0x3EU | R_GPSPI_MISC_CS_KEEP_ACTIVE_MASK, /* MISC (CS0) */
        [12] = R_GPSPI_DMA_CONF_DMA_RX_ENA_MASK,      /* DMA_CONF */
        [13] = GPSPI_INT_DMA_SEG_TRANS_DONE,          /* DMA_INT_ENA */
    };
    uint32_t conf1[15] = {
        [0]  = (2U << 28) | 0x7FFFU,
        [2]  = R_GPSPI_CTRL_D_POL_MASK,
        [3]  = 0x80003043U,
        [4]  = R_GPSPI_USER_USR_MISO_MASK,            /* USR_CONF_NXT = 0 */
        [7]  = 64 * 8 - 1,
        [8]  = 0x3EU,                                 /* release CS0 */
        [12] = R_GPSPI_DMA_CONF_DMA_RX_ENA_MASK,
        [13] = GPSPI_INT_DMA_SEG_TRANS_DONE,
    };
    for (int i = 0; i < 15; i++) {
        qtest_writel(qts, conf0_addr + i * 4, conf0[i]);
        qtest_writel(qts, conf1_addr + i * 4, conf1[i]);
    }

    gdma_write_desc(qts, tx_d0, DESC_CFG(60, 60, false), conf0_addr, tx_d1);
    gdma_write_desc(qts, tx_d1, DESC_CFG(60, 60, true), conf1_addr, 0);
    gdma_write_desc(qts, rx_d0, DESC_OWNER | 128, rx_buf, 0);

    gdma_start_out(qts, c, 0, c->spi2_peri, tx_d0);
    gdma_start_in(qts, c, 0, c->spi2_peri, rx_d0);

    esp_reg_writel(qts, base, A_GPSPI_DMA_INT_CLR, GPSPI_INT_ALL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_SLAVE,
                   FIELD_DP32(0, GPSPI_SLAVE, DMA_SEG_MAGIC_VALUE, 2) |
                   R_GPSPI_SLAVE_USR_CONF_MASK);
    gpspi_exec(qts, base);

    g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_DMA_INT_RAW) &
                    (GPSPI_INT_DMA_SEG_TRANS_DONE | GPSPI_INT_TRANS_DONE),
                    ==, GPSPI_INT_DMA_SEG_TRANS_DONE | GPSPI_INT_TRANS_DONE);

    uint8_t got[128];
    qtest_memread(qts, rx_buf, got, 128);
    for (int i = 0; i < 128; i++) {
        uint8_t exp = (uint8_t)(((flash_off + i) * 37 + seed) & 0xFF);
        g_assert_cmphex(got[i], ==, exp);
    }

    /* Wrong SCT magic value triggers SEG_MAGIC_ERR instead of SEG_TRANS_DONE */
    qtest_writel(qts, conf0_addr, (5U << 28) | 0x7FFFU);
    gdma_write_desc(qts, tx_d0, DESC_CFG(60, 60, true), conf0_addr, 0);
    gdma_start_out(qts, c, 0, c->spi2_peri, tx_d0);
    esp_reg_writel(qts, base, A_GPSPI_DMA_INT_CLR, GPSPI_INT_ALL_MASK);
    gpspi_exec(qts, base);

    uint32_t raw = esp_reg_readl(qts, base, A_GPSPI_DMA_INT_RAW);
    g_assert_true((raw & GPSPI_INT_SEG_MAGIC_ERR) != 0);
    g_assert_cmphex(raw & GPSPI_INT_DMA_SEG_TRANS_DONE, ==, 0);

    qtest_quit(qts);
}

static bool gpspi_irq_pending(QTestState *qts, const GpspiChip *c,
                              int irq_src, int clic_line)
{
    if (c->irq_kind == GPSPI_IRQ_CLIC) {
        uint32_t val = esp_reg_readl(qts, c->clic_base, 0x1000 + clic_line * 4);
        return (val & 1U) != 0;
    }
    uint32_t reg = c->int_status_off + (irq_src / 32) * 4;
    uint32_t val = esp_reg_readl(qts, c->intmtx_base, reg);
    return (val & BIT(irq_src % 32)) != 0;
}

static void test_gpspi_irq_and_reset(const void *data)
{
    const GpspiChip *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);

    struct {
        uint32_t base;
        int irq_src;
        int clic_line;
        uint32_t rst_reg;
        uint32_t rst_bit;
    } insts[2] = {
        { c->spi2_base, c->spi2_irq, 20, c->spi2_rst_reg, c->spi2_rst_bit },
        { c->spi3_base, c->spi3_irq, 21, c->spi3_rst_reg, c->spi3_rst_bit },
    };

    for (int i = 0; i < 2; i++) {
        if (!insts[i].base) {
            continue;
        }
        /* Route SPI IRQ source to CLIC line when using CLIC */
        if (c->irq_kind == GPSPI_IRQ_CLIC) {
            esp_reg_writel(qts, c->intmtx_base, insts[i].irq_src * 4,
                           insts[i].clic_line);
        }
        g_assert_false(gpspi_irq_pending(qts, c, insts[i].irq_src,
                                         insts[i].clic_line));

        /* Software-forced TRANS_DONE (used by spi_hal_init) */
        esp_reg_writel(qts, insts[i].base, A_GPSPI_DMA_INT_ENA,
                       GPSPI_INT_TRANS_DONE);
        esp_reg_writel(qts, insts[i].base,
                       c->c3_layout ? A_GPSPI_DMA_INT_RAW : A_GPSPI_DMA_INT_SET,
                       GPSPI_INT_TRANS_DONE);
        g_assert_cmphex(esp_reg_readl(qts, insts[i].base, A_GPSPI_DMA_INT_ST),
                        ==, GPSPI_INT_TRANS_DONE);
        g_assert_true(gpspi_irq_pending(qts, c, insts[i].irq_src,
                                        insts[i].clic_line));

        /* Clear lowers IRQ */
        esp_reg_writel(qts, insts[i].base, A_GPSPI_DMA_INT_CLR,
                       GPSPI_INT_TRANS_DONE);
        g_assert_cmphex(esp_reg_readl(qts, insts[i].base, A_GPSPI_DMA_INT_ST),
                        ==, 0);
        g_assert_false(gpspi_irq_pending(qts, c, insts[i].irq_src,
                                         insts[i].clic_line));

        /* Transaction raises TRANS_DONE IRQ */
        esp_reg_writel(qts, insts[i].base, A_GPSPI_W0, 0xDEADBEEF);
        gpspi_exec(qts, insts[i].base);
        g_assert_true(gpspi_irq_pending(qts, c, insts[i].irq_src,
                                        insts[i].clic_line));

        /* Peripheral reset clears registers and lowers IRQ */
        uint32_t cur = esp_reg_readl(qts, c->rst_base, insts[i].rst_reg);
        esp_reg_writel(qts, c->rst_base, insts[i].rst_reg,
                       cur | insts[i].rst_bit);
        esp_reg_writel(qts, c->rst_base, insts[i].rst_reg,
                       cur & ~insts[i].rst_bit);

        g_assert_cmphex(esp_reg_readl(qts, insts[i].base, A_GPSPI_W0), ==, 0);
        g_assert_cmphex(esp_reg_readl(qts, insts[i].base, A_GPSPI_DMA_INT_ENA),
                        ==, 0);
        g_assert_cmphex(esp_reg_readl(qts, insts[i].base, A_GPSPI_DMA_INT_RAW),
                        ==, 0);
        g_assert_false(gpspi_irq_pending(qts, c, insts[i].irq_src,
                                         insts[i].clic_line));
    }

    qtest_quit(qts);
}

static void testdev_read_stats(QTestState *qts, uint32_t base, int cs,
                               uint32_t out[8])
{
    gpspi_select_cs(qts, base, cs, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF, 0);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) | 0x05U);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 32 * 8 - 1);
    gpspi_exec(qts, base);

    for (int i = 0; i < 8; i++) {
        out[i] = esp_reg_readl(qts, base, A_GPSPI_W0 + i * 4);
    }
}

static void test_gpspi_vector_bulk(const void *data)
{
    const GpspiChip *c = data;
    g_autofree char *img = create_pattern_flash(4 * MiB, 0x77);

    /*
     * Attach a standard byte-wise flash on CS0 and a vectored QSPI test device
     * on CS1 of the same SSIBus (spi2) to verify coexistence and dispatch.
     */
    QTestState *qts = qtest_initf(
        "-machine %s "
        "-drive id=fv0,file=%s,if=none,format=raw "
        "-device gd25q32,bus=spi2,cs=0,drive=fv0 "
        "-device esp-ssi-testdev,bus=spi2,cs=1,size=65536",
        c->machine, img);
    g_unlink(img);

    const uint32_t base = c->spi2_base;
    const uint32_t ram = c->ram_base + 0x28000;

    /* 1. CS0 ordinary SSIPeripheral uses byte-wise path without touching CS1 */
    g_assert_cmphex(gpspi_read_jedec_id(qts, base, 0), ==, 0x1640C8);

    uint32_t stats[8];
    testdev_read_stats(qts, base, 1, stats);
    g_assert_cmpuint(stats[0], ==, 0); /* vec_count */
    g_assert_cmpuint(stats[1], ==, 0); /* byte_count */

    /*
     * 2. Multi-descriptor scatter-gather QSPI bulk TX (3 non-contiguous SRAM
     * buffers: 100 + 250 + 150 = 500 bytes, 1-line cmd/addr, 4-line data).
     */
    const uint32_t tx_d0 = ram + 0x0000;
    const uint32_t tx_d1 = ram + 0x0010;
    const uint32_t tx_d2 = ram + 0x0020;
    const uint32_t tx_b0 = ram + 0x1000;
    const uint32_t tx_b1 = ram + 0x1400;
    const uint32_t tx_b2 = ram + 0x1800;

    uint8_t src500[500];
    for (int i = 0; i < 500; i++) {
        src500[i] = (uint8_t)((i * 13 + 0x21) & 0xFF);
    }
    qtest_memwrite(qts, tx_b0, src500, 100);
    qtest_memwrite(qts, tx_b1, src500 + 100, 250);
    qtest_memwrite(qts, tx_b2, src500 + 350, 150);

    gdma_write_desc(qts, tx_d0, DESC_CFG(100, 100, false), tx_b0, tx_d1);
    gdma_write_desc(qts, tx_d1, DESC_CFG(250, 250, false), tx_b1, tx_d2);
    gdma_write_desc(qts, tx_d2, DESC_CFG(150, 150, true), tx_b2, 0);
    gdma_start_out(qts, c, 0, c->spi2_peri, tx_d0);

    gpspi_select_cs(qts, base, 1, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF,
                   R_GPSPI_DMA_CONF_DMA_TX_ENA_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_ADDR_MASK |
                   R_GPSPI_USER_USR_MOSI_MASK | R_GPSPI_USER_FWRITE_QUAD_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER1,
                   FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23));
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) | 0x32U);
    esp_reg_writel(qts, base, A_GPSPI_ADDR, 0x000100U << 8);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 500 * 8 - 1);
    gpspi_exec(qts, base);

    testdev_read_stats(qts, base, 1, stats);
    g_assert_cmpuint(stats[0], ==, 1); /* vec_count */
    g_assert_cmpuint(stats[1], ==, 0); /* byte_count */
    g_assert_cmphex(stats[2], ==, 0x32U | (8U << 16));
    g_assert_cmphex(stats[3], ==, 0x000100U);
    g_assert_cmphex(stats[4], ==, 1U | (1U << 8) | (4U << 16) | (0U << 24));
    g_assert_cmpuint(stats[6] & 0xFFFFU, ==, 3); /* tx_iov_cnt == 3 */
    g_assert_cmpuint(stats[7], ==, 500);

    /*
     * 3. Multi-segment CS_KEEP_ACTIVE QSPI streaming (like a display
     * framebuffer write): segment 1 writes 256B with cmd 0x32 + addr 0x000400,
     * segment 2 continues with no cmd/addr across 2 descriptors (128B + 128B).
     */
    uint8_t fb512[512];
    for (int i = 0; i < 512; i++) {
        fb512[i] = (uint8_t)((i * 29 + 0x55) & 0xFF);
    }
    const uint32_t fb_b0 = ram + 0x2000;
    const uint32_t fb_b1 = ram + 0x2400;
    const uint32_t fb_b2 = ram + 0x2800;
    qtest_memwrite(qts, fb_b0, fb512, 256);
    qtest_memwrite(qts, fb_b1, fb512 + 256, 128);
    qtest_memwrite(qts, fb_b2, fb512 + 384, 128);

    gdma_write_desc(qts, tx_d0, DESC_CFG(256, 256, true), fb_b0, 0);
    gdma_start_out(qts, c, 0, c->spi2_peri, tx_d0);

    gpspi_select_cs(qts, base, 1, true);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF,
                   R_GPSPI_DMA_CONF_DMA_TX_ENA_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_ADDR_MASK |
                   R_GPSPI_USER_USR_MOSI_MASK | R_GPSPI_USER_FWRITE_QUAD_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER1,
                   FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23));
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) | 0x32U);
    esp_reg_writel(qts, base, A_GPSPI_ADDR, 0x000400U << 8);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 256 * 8 - 1);
    gpspi_exec(qts, base);

    /* Continuation segment: no command or address, CS released at end */
    gdma_write_desc(qts, tx_d0, DESC_CFG(128, 128, false), fb_b1, tx_d1);
    gdma_write_desc(qts, tx_d1, DESC_CFG(128, 128, true), fb_b2, 0);
    gdma_start_out(qts, c, 0, c->spi2_peri, tx_d0);

    gpspi_select_cs(qts, base, 1, false);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_MOSI_MASK | R_GPSPI_USER_FWRITE_QUAD_MASK);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 256 * 8 - 1);
    gpspi_exec(qts, base);

    /*
     * 4. Scatter-gather QSPI Quad I/O Read (0xEB, 4-line addr, 6 dummy cycles,
     * 4-line RX) into 3 non-contiguous RX descriptors (128 + 200 + 184 = 512B).
     */
    const uint32_t rx_d0 = ram + 0x0100;
    const uint32_t rx_d1 = ram + 0x0110;
    const uint32_t rx_d2 = ram + 0x0120;
    const uint32_t rx_b0 = ram + 0x3000;
    const uint32_t rx_b1 = ram + 0x3400;
    const uint32_t rx_b2 = ram + 0x3800;

    gdma_write_desc(qts, rx_d0, DESC_CFG(128, 0, false), rx_b0, rx_d1);
    gdma_write_desc(qts, rx_d1, DESC_CFG(200, 0, false), rx_b1, rx_d2);
    gdma_write_desc(qts, rx_d2, DESC_CFG(184, 0, false), rx_b2, 0);
    gdma_start_in(qts, c, 0, c->spi2_peri, rx_d0);

    gpspi_select_cs(qts, base, 1, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK |
                   R_GPSPI_CTRL_FADDR_QUAD_MASK | R_GPSPI_CTRL_FREAD_QUAD_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF,
                   R_GPSPI_DMA_CONF_DMA_RX_ENA_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_ADDR_MASK |
                   R_GPSPI_USER_USR_DUMMY_MASK | R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER1,
                   FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23) |
                   FIELD_DP32(0, GPSPI_USER1, USR_DUMMY_CYCLELEN, 5));
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) | 0xEBU);
    esp_reg_writel(qts, base, A_GPSPI_ADDR, 0x000400U << 8);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 512 * 8 - 1);
    gpspi_exec(qts, base);

    uint8_t rx512[512];
    qtest_memread(qts, rx_b0, rx512, 128);
    qtest_memread(qts, rx_b1, rx512 + 128, 200);
    qtest_memread(qts, rx_b2, rx512 + 328, 184);
    g_assert_cmpmem(rx512, 512, fb512, 512);

    testdev_read_stats(qts, base, 1, stats);
    g_assert_cmphex(stats[2], ==, 0xEBU | (8U << 16));
    g_assert_cmphex(stats[3], ==, 0x000400U);
    g_assert_cmphex(stats[4], ==, 1U | (4U << 8) | (0U << 16) | (4U << 24));
    g_assert_cmphex(stats[5], ==, 6U | (4U << 16)); /* 6 dummy cycles, 4-line */
    g_assert_cmpuint(stats[6] >> 16, ==, 3);        /* rx_iov_cnt == 3 */
    g_assert_cmpuint(stats[7], ==, 512);

    /*
     * 5. Full-duplex vectored GDMA with mismatched scatter-gather lists:
     * 2 TX descriptors (60 + 40 = 100B) and 3 RX descriptors (30 + 30 + 40).
     */
    uint8_t fd_tx[100];
    for (int i = 0; i < 100; i++) {
        fd_tx[i] = (uint8_t)((i * 7 + 3) & 0xFF);
    }
    qtest_memwrite(qts, tx_b0, fd_tx, 60);
    qtest_memwrite(qts, tx_b1, fd_tx + 60, 40);
    gdma_write_desc(qts, tx_d0, DESC_CFG(60, 60, false), tx_b0, tx_d1);
    gdma_write_desc(qts, tx_d1, DESC_CFG(40, 40, true), tx_b1, 0);
    gdma_write_desc(qts, rx_d0, DESC_CFG(30, 0, false), rx_b0, rx_d1);
    gdma_write_desc(qts, rx_d1, DESC_CFG(30, 0, false), rx_b1, rx_d2);
    gdma_write_desc(qts, rx_d2, DESC_CFG(40, 0, false), rx_b2, 0);
    gdma_start_out(qts, c, 0, c->spi2_peri, tx_d0);
    gdma_start_in(qts, c, 0, c->spi2_peri, rx_d0);

    gpspi_select_cs(qts, base, 1, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF,
                   R_GPSPI_DMA_CONF_DMA_TX_ENA_MASK |
                   R_GPSPI_DMA_CONF_DMA_RX_ENA_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_MOSI_MASK |
                   R_GPSPI_USER_USR_MISO_MASK | R_GPSPI_USER_DOUTDIN_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) | 0x06U);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 100 * 8 - 1);
    gpspi_exec(qts, base);

    uint8_t fd_rx[100];
    qtest_memread(qts, rx_b0, fd_rx, 30);
    qtest_memread(qts, rx_b1, fd_rx + 30, 30);
    qtest_memread(qts, rx_b2, fd_rx + 60, 40);
    for (int i = 0; i < 100; i++) {
        g_assert_cmphex(fd_rx[i], ==, fd_tx[i] ^ 0x5AU);
    }

    testdev_read_stats(qts, base, 1, stats);
    g_assert_cmpuint((stats[5] >> 24) & 1U, ==, 1); /* full_duplex */
    g_assert_cmpuint(stats[6] & 0xFFFFU, ==, 2);    /* tx_iov_cnt == 2 */
    g_assert_cmpuint(stats[6] >> 16, ==, 3);        /* rx_iov_cnt == 3 */
    g_assert_cmpuint(stats[1], ==, 0);              /* byte_count still 0 */

    /*
     * 6. Vectored decline fallback: cmd 0xFE returns false from transfer_vec(),
     * falling back to byte-wise ssi_transfer() (returns b ^ 0xA5).
     */
    gpspi_select_cs(qts, base, 1, false);
    esp_reg_writel(qts, base, A_GPSPI_CTRL, R_GPSPI_CTRL_D_POL_MASK);
    esp_reg_writel(qts, base, A_GPSPI_DMA_CONF, 0);
    esp_reg_writel(qts, base, A_GPSPI_USER,
                   R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_USR_MOSI_MASK |
                   R_GPSPI_USER_USR_MISO_MASK);
    esp_reg_writel(qts, base, A_GPSPI_USER2,
                   FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) | 0xFEU);
    esp_reg_writel(qts, base, A_GPSPI_MS_DLEN, 31);
    esp_reg_writel(qts, base, A_GPSPI_W0, 0x11223344U);
    gpspi_exec(qts, base);

    /* D_POL=1 sends 0xFF during RX phase -> 0xFF ^ 0xA5 = 0x5A per byte */
    g_assert_cmphex(esp_reg_readl(qts, base, A_GPSPI_W0), ==, 0x5A5A5A5AU);
    testdev_read_stats(qts, base, 1, stats);
    g_assert_cmpuint(stats[1], ==, 9); /* 1 cmd + 4 TX + 4 RX bytes */

    /* CS0 flash still responds cleanly after CS1 vectored transfers */
    g_assert_cmphex(gpspi_read_jedec_id(qts, base, 0), ==, 0x1640C8);

    qtest_quit(qts);
}

static void register_gpspi_tests(void)
{
    for (size_t i = 0; i < ARRAY_SIZE(gpspi_chips); i++) {
        const GpspiChip *c = &gpspi_chips[i];
        if (!qtest_has_machine(c->machine)) {
            continue;
        }
        g_autofree char *p1 = g_strdup_printf("/esp/gpspi/%s/cpu-and-cs",
                                              c->machine);
        g_autofree char *p2 = g_strdup_printf("/esp/gpspi/%s/qspi-modes",
                                              c->machine);
        g_autofree char *p3 = g_strdup_printf("/esp/gpspi/%s/gdma-concurrent",
                                              c->machine);
        g_autofree char *p4 = g_strdup_printf("/esp/gpspi/%s/sct",
                                              c->machine);
        g_autofree char *p5 = g_strdup_printf("/esp/gpspi/%s/irq-and-reset",
                                              c->machine);
        g_autofree char *p6 = g_strdup_printf("/esp/gpspi/%s/vector-bulk",
                                              c->machine);
        qtest_add_data_func(p1, c, test_gpspi_cpu_and_cs);
        qtest_add_data_func(p2, c, test_gpspi_qspi_modes);
        qtest_add_data_func(p3, c, test_gpspi_gdma_and_concurrent);
        qtest_add_data_func(p4, c, test_gpspi_sct);
        qtest_add_data_func(p5, c, test_gpspi_irq_and_reset);
        qtest_add_data_func(p6, c, test_gpspi_vector_bulk);
    }
}

ESP_QTEST_SUITE(register_gpspi_tests)

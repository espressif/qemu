/*
 * Espressif General-Purpose SPI (GP-SPI) master controller
 *
 * Models the GP-SPI2 / GP-SPI3 register interface used on ESP32-P4 and
 * ESP32-S31 (and other recent Espressif SoCs): command/address/dummy/data
 * phases, 1/2/4/8-line modes, CPU buffer and GDMA transfers, SPI2 SCT
 * (Segmented-Configure-Transfer) mode, CS control, and interrupts.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/sysbus.h"
#include "hw/registerfields.h"
#include "hw/ssi/ssi.h"
#include "hw/ssi/esp_ssi_vector.h"
#include "hw/dma/esp_gdma.h"

#define TYPE_ESP_GPSPI "esp.gpspi"
OBJECT_DECLARE_TYPE(ESPGpspiState, ESPGpspiClass, ESP_GPSPI)

#define ESP_GPSPI_IO_SIZE           0x1000
#define ESP_GPSPI_BUF_WORDS         16
#define ESP_GPSPI_MAX_CS            6
#define ESP_GPSPI_C3_DATE           0x02007220U
#define ESP_GPSPI_S3_DATE           0x02101190U
#define ESP_GPSPI_C6_DATE           35656448U
#define ESP_GPSPI_P4_DATE           35680770U
#define ESP_GPSPI_S31_DATE          37761424U

struct ESPGpspiState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    qemu_irq irq;
    SSIBus *spi;
    qemu_irq cs_gpio[ESP_GPSPI_MAX_CS];

    /* Properties */
    char *bus_name;
    uint32_t cs_count;
    uint32_t gdma_periph;
    bool has_sct;
    bool c3_layout;
    uint32_t date_reset;
    ESPGdmaState *gdma;

    /* Registers */
    uint32_t cmd;
    uint32_t addr;
    uint32_t ctrl;
    uint32_t clock;
    uint32_t user;
    uint32_t user1;
    uint32_t user2;
    uint32_t ms_dlen;
    uint32_t misc;
    uint32_t din_mode;
    uint32_t din_num;
    uint32_t dout_mode;
    uint32_t dma_conf;
    uint32_t dma_int_ena;
    uint32_t dma_int_raw;
    uint32_t data_buf[ESP_GPSPI_BUF_WORDS];
    uint32_t slave;
    uint32_t slave1;
    uint32_t clk_gate;
    uint32_t date;

    /* Active CS lines held across transactions when CS_KEEP_ACTIVE is set */
    uint32_t cs_active_mask;
};

struct ESPGpspiClass {
    SysBusDeviceClass parent_class;

    /*
     * Register read/write hooks for subclasses targeting ESP chips with
     * differing GP-SPI register layouts while reusing the common transaction,
     * GDMA, SCT, and vectored SSIBus dispatch logic.
     */
    uint32_t (*reg_read)(ESPGpspiState *s, hwaddr addr);
    void (*reg_write)(ESPGpspiState *s, hwaddr addr, uint32_t val);
};

REG32(GPSPI_CMD, 0x000)
    FIELD(GPSPI_CMD, CONF_BITLEN, 0, 18)
    FIELD(GPSPI_CMD, UPDATE, 23, 1)
    FIELD(GPSPI_CMD, USR, 24, 1)

REG32(GPSPI_ADDR, 0x004)
    FIELD(GPSPI_ADDR, USR_ADDR_VALUE, 0, 32)

REG32(GPSPI_CTRL, 0x008)
    FIELD(GPSPI_CTRL, DUMMY_OUT, 3, 1)
    FIELD(GPSPI_CTRL, FADDR_DUAL, 5, 1)
    FIELD(GPSPI_CTRL, FADDR_QUAD, 6, 1)
    FIELD(GPSPI_CTRL, FADDR_OCT, 7, 1)
    FIELD(GPSPI_CTRL, FCMD_DUAL, 8, 1)
    FIELD(GPSPI_CTRL, FCMD_QUAD, 9, 1)
    FIELD(GPSPI_CTRL, FCMD_OCT, 10, 1)
    FIELD(GPSPI_CTRL, FREAD_DUAL, 14, 1)
    FIELD(GPSPI_CTRL, FREAD_QUAD, 15, 1)
    FIELD(GPSPI_CTRL, FREAD_OCT, 16, 1)
    FIELD(GPSPI_CTRL, Q_POL, 18, 1)
    FIELD(GPSPI_CTRL, D_POL, 19, 1)
    FIELD(GPSPI_CTRL, HOLD_POL, 20, 1)
    FIELD(GPSPI_CTRL, WP_POL, 21, 1)
    FIELD(GPSPI_CTRL, RD_BIT_ORDER, 23, 2)
    FIELD(GPSPI_CTRL, WR_BIT_ORDER, 25, 2)
    FIELD(GPSPI_CTRL, C3_RD_BIT_ORDER, 25, 1)
    FIELD(GPSPI_CTRL, C3_WR_BIT_ORDER, 26, 1)

REG32(GPSPI_CLOCK, 0x00C)
    FIELD(GPSPI_CLOCK, CLKCNT_L, 0, 6)
    FIELD(GPSPI_CLOCK, CLKCNT_H, 6, 6)
    FIELD(GPSPI_CLOCK, CLKCNT_N, 12, 6)
    FIELD(GPSPI_CLOCK, CLKDIV_PRE, 18, 4)
    FIELD(GPSPI_CLOCK, CLK_EQU_SYSCLK, 31, 1)

REG32(GPSPI_USER, 0x010)
    FIELD(GPSPI_USER, DOUTDIN, 0, 1)
    FIELD(GPSPI_USER, QPI_MODE, 3, 1)
    FIELD(GPSPI_USER, OPI_MODE, 4, 1)
    FIELD(GPSPI_USER, TSCK_I_EDGE, 5, 1)
    FIELD(GPSPI_USER, CS_HOLD, 6, 1)
    FIELD(GPSPI_USER, CS_SETUP, 7, 1)
    FIELD(GPSPI_USER, RSCK_I_EDGE, 8, 1)
    FIELD(GPSPI_USER, CK_OUT_EDGE, 9, 1)
    FIELD(GPSPI_USER, FWRITE_DUAL, 12, 1)
    FIELD(GPSPI_USER, FWRITE_QUAD, 13, 1)
    FIELD(GPSPI_USER, FWRITE_OCT, 14, 1)
    FIELD(GPSPI_USER, USR_CONF_NXT, 15, 1)
    FIELD(GPSPI_USER, SIO, 17, 1)
    FIELD(GPSPI_USER, USR_MISO_HIGHPART, 24, 1)
    FIELD(GPSPI_USER, USR_MOSI_HIGHPART, 25, 1)
    FIELD(GPSPI_USER, USR_DUMMY_IDLE, 26, 1)
    FIELD(GPSPI_USER, USR_MOSI, 27, 1)
    FIELD(GPSPI_USER, USR_MISO, 28, 1)
    FIELD(GPSPI_USER, USR_DUMMY, 29, 1)
    FIELD(GPSPI_USER, USR_ADDR, 30, 1)
    FIELD(GPSPI_USER, USR_COMMAND, 31, 1)

REG32(GPSPI_USER1, 0x014)
    FIELD(GPSPI_USER1, USR_DUMMY_CYCLELEN, 0, 8)
    FIELD(GPSPI_USER1, MST_WFULL_ERR_END_EN, 16, 1)
    FIELD(GPSPI_USER1, CS_SETUP_TIME, 17, 5)
    FIELD(GPSPI_USER1, CS_HOLD_TIME, 22, 5)
    FIELD(GPSPI_USER1, USR_ADDR_BITLEN, 27, 5)

REG32(GPSPI_USER2, 0x018)
    FIELD(GPSPI_USER2, USR_COMMAND_VALUE, 0, 16)
    FIELD(GPSPI_USER2, MST_REMPTY_ERR_END_EN, 27, 1)
    FIELD(GPSPI_USER2, USR_COMMAND_BITLEN, 28, 4)

REG32(GPSPI_MS_DLEN, 0x01C)
    FIELD(GPSPI_MS_DLEN, MS_DATA_BITLEN, 0, 18)

REG32(GPSPI_MISC, 0x020)
    FIELD(GPSPI_MISC, CS0_DIS, 0, 1)
    FIELD(GPSPI_MISC, CS1_DIS, 1, 1)
    FIELD(GPSPI_MISC, CS2_DIS, 2, 1)
    FIELD(GPSPI_MISC, CS3_DIS, 3, 1)
    FIELD(GPSPI_MISC, CS4_DIS, 4, 1)
    FIELD(GPSPI_MISC, CS5_DIS, 5, 1)
    FIELD(GPSPI_MISC, CK_DIS, 6, 1)
    FIELD(GPSPI_MISC, MASTER_CS_POL, 7, 6)
    FIELD(GPSPI_MISC, CLK_DATA_DTR_EN, 16, 1)
    FIELD(GPSPI_MISC, DATA_DTR_EN, 17, 1)
    FIELD(GPSPI_MISC, ADDR_DTR_EN, 18, 1)
    FIELD(GPSPI_MISC, CMD_DTR_EN, 19, 1)
    FIELD(GPSPI_MISC, SLAVE_CS_POL, 23, 1)
    FIELD(GPSPI_MISC, DQS_IDLE_EDGE, 24, 1)
    FIELD(GPSPI_MISC, CK_IDLE_EDGE, 29, 1)
    FIELD(GPSPI_MISC, CS_KEEP_ACTIVE, 30, 1)
    FIELD(GPSPI_MISC, QUAD_DIN_PIN_SWAP, 31, 1)

REG32(GPSPI_DIN_MODE, 0x024)
REG32(GPSPI_DIN_NUM, 0x028)
REG32(GPSPI_DOUT_MODE, 0x02C)

REG32(GPSPI_DMA_CONF, 0x030)
    FIELD(GPSPI_DMA_CONF, DMA_OUTFIFO_EMPTY, 0, 1)
    FIELD(GPSPI_DMA_CONF, DMA_INFIFO_FULL, 1, 1)
    FIELD(GPSPI_DMA_CONF, DMA_SLV_SEG_TRANS_EN, 18, 1)
    FIELD(GPSPI_DMA_CONF, SLV_RX_SEG_TRANS_CLR_EN, 19, 1)
    FIELD(GPSPI_DMA_CONF, SLV_TX_SEG_TRANS_CLR_EN, 20, 1)
    FIELD(GPSPI_DMA_CONF, RX_EOF_EN, 21, 1)
    FIELD(GPSPI_DMA_CONF, DMA_RX_ENA, 27, 1)
    FIELD(GPSPI_DMA_CONF, DMA_TX_ENA, 28, 1)
    FIELD(GPSPI_DMA_CONF, RX_AFIFO_RST, 29, 1)
    FIELD(GPSPI_DMA_CONF, BUF_AFIFO_RST, 30, 1)
    FIELD(GPSPI_DMA_CONF, DMA_AFIFO_RST, 31, 1)

REG32(GPSPI_DMA_INT_ENA, 0x034)
REG32(GPSPI_DMA_INT_CLR, 0x038)
REG32(GPSPI_DMA_INT_RAW, 0x03C)
REG32(GPSPI_DMA_INT_ST, 0x040)
REG32(GPSPI_DMA_INT_SET, 0x044)

#define GPSPI_INT_DMA_INFIFO_FULL_ERR       BIT(0)
#define GPSPI_INT_DMA_OUTFIFO_EMPTY_ERR     BIT(1)
#define GPSPI_INT_TRANS_DONE                BIT(12)
#define GPSPI_INT_DMA_SEG_TRANS_DONE        BIT(13)
#define GPSPI_INT_SEG_MAGIC_ERR             BIT(14)
#define GPSPI_INT_MST_RX_AFIFO_WFULL_ERR    BIT(17)
#define GPSPI_INT_MST_TX_AFIFO_REMPTY_ERR   BIT(18)
#define GPSPI_INT_ALL_MASK                  0x001FFFFFU

REG32(GPSPI_W0, 0x098)
REG32(GPSPI_W15, 0x0D4)

REG32(GPSPI_SLAVE, 0x0E0)
    FIELD(GPSPI_SLAVE, CLK_MODE, 0, 2)
    FIELD(GPSPI_SLAVE, CLK_MODE_13, 2, 1)
    FIELD(GPSPI_SLAVE, RSCK_DATA_OUT, 3, 1)
    FIELD(GPSPI_SLAVE, SLV_RDDMA_BITLEN_EN, 8, 1)
    FIELD(GPSPI_SLAVE, SLV_WRDMA_BITLEN_EN, 9, 1)
    FIELD(GPSPI_SLAVE, SLV_RDBUF_BITLEN_EN, 10, 1)
    FIELD(GPSPI_SLAVE, SLV_WRBUF_BITLEN_EN, 11, 1)
    FIELD(GPSPI_SLAVE, DMA_SEG_MAGIC_VALUE, 22, 4)
    FIELD(GPSPI_SLAVE, SLAVE_MODE, 26, 1)
    FIELD(GPSPI_SLAVE, SOFT_RESET, 27, 1)
    FIELD(GPSPI_SLAVE, USR_CONF, 28, 1)
    FIELD(GPSPI_SLAVE, MST_FD_WAIT_DMA_TX_DATA, 29, 1)

REG32(GPSPI_SLAVE1, 0x0E4)
REG32(GPSPI_CLK_GATE, 0x0E8)
REG32(GPSPI_DATE, 0x0F0)

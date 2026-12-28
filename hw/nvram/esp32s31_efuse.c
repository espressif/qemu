/*
 * ESP32-S31 eFuse controller emulation
 *
 * Block layout (79 words from 0x2C..0x164):
 *   BLOCK0: 9 words (RD_WR_DIS + RD_REPEAT_DATA0..7)
 *   BLOCK1: 6 words (RD_MAC_SYS0..5)
 *   BLOCK2..BLOCK9: 8 words each (SYS_PART1, USR_DATA, KEY0..KEY4, SYS_PART2)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/module.h"
#include "qemu/bitops.h"
#include "qapi/error.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "sysemu/block-backend-io.h"
#include "hw/nvram/esp32s31_efuse.h"

#define EFUSE_PGM_DATA0_OFF         0x000
#define EFUSE_PGM_CHECK0_OFF        0x020
#define EFUSE_DATA_START_OFF        0x02C
#define EFUSE_DATA_END_OFF          0x168
#define EFUSE_DATE_OFF              0x190
#define EFUSE_CLK_OFF               0x1C8
#define EFUSE_CONF_OFF              0x1CC
#define EFUSE_ECDSA_OFF             0x1D0
#define EFUSE_STATUS_OFF            0x1D4
#define EFUSE_CMD_OFF               0x1D8
#define EFUSE_INT_RAW_OFF           0x1DC
#define EFUSE_INT_ST_OFF            0x1E0
#define EFUSE_INT_ENA_OFF           0x1E4
#define EFUSE_INT_CLR_OFF           0x1E8
#define EFUSE_DAC_CONF_OFF          0x1EC
#define EFUSE_RD_TIM_CONF_OFF       0x1F0
#define EFUSE_WR_TIM_CONF1_OFF      0x1F4
#define EFUSE_WR_TIM_CONF2_OFF      0x1F8
#define EFUSE_WR_TIM_RS_BYPASS_OFF  0x1FC

#define EFUSE_OP_CODE_PGM           0x5A5A
#define EFUSE_OP_CODE_READ          0x5AA5
#define EFUSE_CMD_READ              (1U << 0)
#define EFUSE_CMD_PGM               (1U << 1)
#define EFUSE_INT_READ_DONE         (1U << 0)
#define EFUSE_INT_PGM_DONE          (1U << 1)
#define EFUSE_STATE_IDLE            1U

/* Default locally-administered MAC in BLOCK1 (RD_MAC_SYS0/1 at word 9/10) */
#define S31_DEFAULT_MAC0            0x3456789AU
#define S31_DEFAULT_MAC1            0x00000212U

static void esp32s31_efuse_block_bounds(uint32_t block, uint32_t *word_off,
                                        uint32_t *word_cnt)
{
    if (block == 0) {
        *word_off = 0;
        *word_cnt = 9;
    } else if (block == 1) {
        *word_off = 9;
        *word_cnt = 6;
    } else {
        *word_off = 15 + (block - 2) * 8;
        *word_cnt = 8;
    }
}

static void esp32s31_efuse_update_irq(ESP32S31EfuseState *s)
{
    qemu_set_irq(s->irq, (s->int_raw & s->int_ena) != 0);
}

static void esp32s31_efuse_load_defaults(ESP32S31EfuseState *s)
{
    memset(s->data, 0, sizeof(s->data));
    /* Wafer version v0.0 (RD_MAC_SYS3 = 0), default MAC in RD_MAC_SYS0/1 */
    s->data[9] = S31_DEFAULT_MAC0;
    s->data[10] = S31_DEFAULT_MAC1;
}

static void esp32s31_efuse_reload(ESP32S31EfuseState *s)
{
    if (s->blk) {
        const size_t sz = sizeof(s->data);
        const int64_t len = blk_getlength(s->blk);
        if (len >= (int64_t)sz) {
            blk_pread(s->blk, 0, sz, s->data, 0);
        } else if (len > 0) {
            memset(s->data, 0, sz);
            blk_pread(s->blk, 0, len, s->data, 0);
        }
    }
}

static void esp32s31_efuse_program_block(ESP32S31EfuseState *s, uint32_t block)
{
    if (block >= ESP32S31_EFUSE_BLOCK_COUNT) {
        return;
    }
    uint32_t word_off = 0;
    uint32_t word_cnt = 0;
    esp32s31_efuse_block_bounds(block, &word_off, &word_cnt);

    const uint32_t pgm_words = MIN(word_cnt, 8U);
    for (uint32_t i = 0; i < pgm_words; i++) {
        s->data[word_off + i] |= s->pgm_data[i];
    }

    if (s->blk) {
        blk_pwrite(s->blk, word_off * sizeof(uint32_t),
                   pgm_words * sizeof(uint32_t), &s->data[word_off], 0);
    }
}

static uint64_t esp32s31_efuse_read(void *opaque, hwaddr addr,
                                    unsigned int size)
{
    ESP32S31EfuseState *s = ESP32S31_EFUSE(opaque);

    if (addr < EFUSE_PGM_CHECK0_OFF) {
        return s->pgm_data[addr / 4];
    }
    if (addr < EFUSE_DATA_START_OFF) {
        return s->pgm_check[(addr - EFUSE_PGM_CHECK0_OFF) / 4];
    }
    if (addr >= EFUSE_DATA_START_OFF && addr < EFUSE_DATA_END_OFF) {
        return s->data[(addr - EFUSE_DATA_START_OFF) / 4];
    }

    switch (addr) {
    case EFUSE_DATE_OFF:
        return ESP32S31_EFUSE_DATE_VALUE;
    case EFUSE_CLK_OFF:
        return s->clk;
    case EFUSE_CONF_OFF:
        return s->conf;
    case EFUSE_ECDSA_OFF:
        return s->ecdsa;
    case EFUSE_STATUS_OFF:
        return s->status;
    case EFUSE_CMD_OFF:
        return s->cmd;
    case EFUSE_INT_RAW_OFF:
        return s->int_raw;
    case EFUSE_INT_ST_OFF:
        return s->int_raw & s->int_ena;
    case EFUSE_INT_ENA_OFF:
        return s->int_ena;
    case EFUSE_DAC_CONF_OFF:
        return s->dac_conf;
    case EFUSE_RD_TIM_CONF_OFF:
        return s->rd_tim_conf;
    case EFUSE_WR_TIM_CONF1_OFF:
        return s->wr_tim_conf1;
    case EFUSE_WR_TIM_CONF2_OFF:
        return s->wr_tim_conf2;
    case EFUSE_WR_TIM_RS_BYPASS_OFF:
        return s->wr_tim_conf0_rs_bypass;
    default:
        return 0;
    }
}

static void esp32s31_efuse_write(void *opaque, hwaddr addr, uint64_t value,
                                 unsigned int size)
{
    ESP32S31EfuseState *s = ESP32S31_EFUSE(opaque);

    if (addr < EFUSE_PGM_CHECK0_OFF) {
        s->pgm_data[addr / 4] = (uint32_t)value;
        return;
    }
    if (addr < EFUSE_DATA_START_OFF) {
        s->pgm_check[(addr - EFUSE_PGM_CHECK0_OFF) / 4] = (uint32_t)value;
        return;
    }

    switch (addr) {
    case EFUSE_CLK_OFF:
        s->clk = (uint32_t)value;
        break;
    case EFUSE_CONF_OFF:
        s->conf = (uint32_t)value;
        break;
    case EFUSE_ECDSA_OFF:
        s->ecdsa = (uint32_t)value;
        break;
    case EFUSE_CMD_OFF: {
        const uint32_t op = s->conf & 0xFFFF;
        if ((value & EFUSE_CMD_READ) && op == EFUSE_OP_CODE_READ) {
            esp32s31_efuse_reload(s);
            s->int_raw |= EFUSE_INT_READ_DONE;
            esp32s31_efuse_update_irq(s);
        } else if ((value & EFUSE_CMD_PGM) && op == EFUSE_OP_CODE_PGM) {
            const uint32_t blk_num = extract32(value, 2, 4);
            esp32s31_efuse_program_block(s, blk_num);
            s->int_raw |= EFUSE_INT_PGM_DONE;
            esp32s31_efuse_update_irq(s);
        }
        s->cmd = 0;
        break;
    }
    case EFUSE_INT_ENA_OFF:
        s->int_ena = (uint32_t)value & 0x3;
        esp32s31_efuse_update_irq(s);
        break;
    case EFUSE_INT_CLR_OFF:
        s->int_raw &= ~(uint32_t)value;
        esp32s31_efuse_update_irq(s);
        break;
    case EFUSE_DAC_CONF_OFF:
        s->dac_conf = (uint32_t)value;
        break;
    case EFUSE_RD_TIM_CONF_OFF:
        s->rd_tim_conf = (uint32_t)value;
        break;
    case EFUSE_WR_TIM_CONF1_OFF:
        s->wr_tim_conf1 = (uint32_t)value;
        break;
    case EFUSE_WR_TIM_CONF2_OFF:
        s->wr_tim_conf2 = (uint32_t)value;
        break;
    case EFUSE_WR_TIM_RS_BYPASS_OFF:
        /* RS bypass update bit is self-clearing */
        s->wr_tim_conf0_rs_bypass = (uint32_t)value & ~(1U << 0);
        break;
    default:
        break;
    }
}

static const MemoryRegionOps esp32s31_efuse_ops = {
    .read = esp32s31_efuse_read,
    .write = esp32s31_efuse_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_efuse_reset_hold(Object *obj, ResetType type)
{
    ESP32S31EfuseState *s = ESP32S31_EFUSE(obj);

    memset(s->pgm_data, 0, sizeof(s->pgm_data));
    memset(s->pgm_check, 0, sizeof(s->pgm_check));
    s->clk = 0x2;
    s->conf = 0;
    s->ecdsa = 0;
    s->status = EFUSE_STATE_IDLE;
    s->cmd = 0;
    s->int_raw = EFUSE_INT_READ_DONE;
    s->int_ena = 0;
    if (s->blk) {
        esp32s31_efuse_reload(s);
    }
    qemu_irq_lower(s->irq);
}

static void esp32s31_efuse_realize(DeviceState *dev, Error **errp)
{
    ESP32S31EfuseState *s = ESP32S31_EFUSE(dev);

    if (s->blk) {
        if (!blk_supports_write_perm(s->blk)) {
            error_setg(errp, "%s: block device is not writeable", __func__);
            return;
        }
        uint64_t perm = BLK_PERM_CONSISTENT_READ | BLK_PERM_WRITE;
        if (blk_set_perm(s->blk, perm, BLK_PERM_ALL, errp) != 0) {
            return;
        }
        esp32s31_efuse_reload(s);
    } else {
        esp32s31_efuse_load_defaults(s);
    }
    esp32s31_efuse_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}

static void esp32s31_efuse_init(Object *obj)
{
    ESP32S31EfuseState *s = ESP32S31_EFUSE(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s31_efuse_ops, s,
                          TYPE_ESP32S31_EFUSE, ESP32S31_EFUSE_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
}

static Property esp32s31_efuse_props[] = {
    DEFINE_PROP_DRIVE("drive", ESP32S31EfuseState, blk),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp32s31_efuse_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = esp32s31_efuse_realize;
    rc->phases.hold = esp32s31_efuse_reset_hold;
    device_class_set_props(dc, esp32s31_efuse_props);
}

static const TypeInfo esp32s31_efuse_info = {
    .name = TYPE_ESP32S31_EFUSE,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31EfuseState),
    .instance_init = esp32s31_efuse_init,
    .class_init = esp32s31_efuse_class_init,
};

static void esp32s31_efuse_register_types(void)
{
    type_register_static(&esp32s31_efuse_info);
}

type_init(esp32s31_efuse_register_types)

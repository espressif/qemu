/*
 * ESP32-S3 I2C Analog Master controller emulation
 *
 * The I2C Analog Master exposes two host control registers (I2C0_CTRL and
 * I2C1_CTRL) used by ROM and ESP-IDF to read and write internal analog blocks
 * (ULP/BOD, BBPLL, SAR ADC, DIG_REG), plus analog configuration and BBPLL
 * calibration status registers at 0x40..0x48.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/resettable.h"
#include "hw/sysbus.h"
#include "hw/registerfields.h"
#include "hw/misc/esp32s3_i2c_ana_mst.h"

REG32(I2C0_CTRL, 0x00)
    FIELD(I2C0_CTRL, BLOCK,    0, 8)
    FIELD(I2C0_CTRL, REG_ADDR, 8, 8)
    FIELD(I2C0_CTRL, DATA,    16, 8)
    FIELD(I2C0_CTRL, WRITE,   24, 1)
    FIELD(I2C0_CTRL, BUSY,    25, 1)
REG32(I2C1_CTRL, 0x04)
    FIELD(I2C1_CTRL, BLOCK,    0, 8)
    FIELD(I2C1_CTRL, REG_ADDR, 8, 8)
    FIELD(I2C1_CTRL, DATA,    16, 8)
    FIELD(I2C1_CTRL, WRITE,   24, 1)
    FIELD(I2C1_CTRL, BUSY,    25, 1)
REG32(ANA_CONF0, 0x40)
    FIELD(ANA_CONF0, BBPLL_STOP_FORCE_HIGH, 2, 1)
    FIELD(ANA_CONF0, BBPLL_STOP_FORCE_LOW,  3, 1)
    FIELD(ANA_CONF0, BBPLL_CAL_DONE,       24, 1)
REG32(ANA_CONFIG, 0x44)
REG32(ANA_CONFIG2, 0x48)

/* Analog block addresses and calibration status bits (ESP-IDF regi2c_*.h). */
#define I2C_ULP_BLOCK           0x61
#define I2C_ULP_IR_RESETB_REG   0
#define I2C_ULP_IR_RESETB_BIT   BIT(0)
#define I2C_ULP_DONE_REG        3
#define I2C_ULP_O_DONE_FLAG     BIT(0)
#define I2C_ULP_BG_O_DONE_FLAG  BIT(3)
#define I2C_ULP_DONE_MASK       (I2C_ULP_O_DONE_FLAG | I2C_ULP_BG_O_DONE_FLAG)

#define I2C_BBPLL_BLOCK         0x66
#define I2C_BBPLL_STATUS_REG    8
#define I2C_BBPLL_OR_CAL_END    BIT(6)
#define I2C_BBPLL_OR_LOCK       BIT(7)
#define I2C_BBPLL_DONE_MASK     (I2C_BBPLL_OR_CAL_END | I2C_BBPLL_OR_LOCK)

static void i2c_ana_transaction(ESP32S3I2cAnaMstState *s, unsigned host,
                                uint32_t val)
{
    const uint8_t block = FIELD_EX32(val, I2C0_CTRL, BLOCK);
    const uint8_t reg_addr = FIELD_EX32(val, I2C0_CTRL, REG_ADDR) &
                             (ESP32S3_I2C_ANA_MST_REGS - 1);
    /* Transactions complete synchronously, so BUSY always reads back 0. */
    uint32_t ctrl = val & ~R_I2C0_CTRL_BUSY_MASK;

    if (FIELD_EX32(val, I2C0_CTRL, WRITE)) {
        const uint8_t data = FIELD_EX32(val, I2C0_CTRL, DATA);
        s->regs[block][reg_addr] = data;

        /* Holding IR_RESETB low resets o_code calibration; releasing it completes it. */
        if (block == I2C_ULP_BLOCK && reg_addr == I2C_ULP_IR_RESETB_REG) {
            if (data & I2C_ULP_IR_RESETB_BIT) {
                s->regs[I2C_ULP_BLOCK][I2C_ULP_DONE_REG] |= I2C_ULP_DONE_MASK;
            } else {
                s->regs[I2C_ULP_BLOCK][I2C_ULP_DONE_REG] &= ~I2C_ULP_DONE_MASK;
            }
        }
    } else {
        ctrl = FIELD_DP32(ctrl, I2C0_CTRL, DATA, s->regs[block][reg_addr]);
    }

    s->i2c_ctrl[host] = ctrl;
}

static uint64_t esp32s3_i2c_ana_mst_read(void *opaque, hwaddr addr,
                                         unsigned int size)
{
    ESP32S3I2cAnaMstState *s = ESP32S3_I2C_ANA_MST(opaque);

    switch (addr) {
    case A_I2C0_CTRL:
        return s->i2c_ctrl[0];
    case A_I2C1_CTRL:
        return s->i2c_ctrl[1];
    case A_ANA_CONF0:
        /* BBPLL calibration delay is not modeled; report calibration as done. */
        return s->ana_conf0 | R_ANA_CONF0_BBPLL_CAL_DONE_MASK;
    case A_ANA_CONFIG:
        return s->ana_config;
    case A_ANA_CONFIG2:
        return s->ana_config2;
    default:
        return 0;
    }
}

static void esp32s3_i2c_ana_mst_write(void *opaque, hwaddr addr,
                                      uint64_t value, unsigned int size)
{
    ESP32S3I2cAnaMstState *s = ESP32S3_I2C_ANA_MST(opaque);
    const uint32_t val32 = (uint32_t)value;

    switch (addr) {
    case A_I2C0_CTRL:
        i2c_ana_transaction(s, 0, val32);
        break;
    case A_I2C1_CTRL:
        i2c_ana_transaction(s, 1, val32);
        break;
    case A_ANA_CONF0:
        s->ana_conf0 = val32 & ~R_ANA_CONF0_BBPLL_CAL_DONE_MASK;
        break;
    case A_ANA_CONFIG:
        s->ana_config = val32;
        break;
    case A_ANA_CONFIG2:
        s->ana_config2 = val32;
        break;
    default:
        break;
    }
}

static const MemoryRegionOps esp32s3_i2c_ana_mst_ops = {
    .read = esp32s3_i2c_ana_mst_read,
    .write = esp32s3_i2c_ana_mst_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s3_i2c_ana_mst_reset_hold(Object *obj, ResetType type)
{
    ESP32S3I2cAnaMstState *s = ESP32S3_I2C_ANA_MST(obj);

    memset(s->i2c_ctrl, 0, sizeof(s->i2c_ctrl));
    s->ana_conf0 = 0;
    s->ana_config = 0;
    s->ana_config2 = 0;
    memset(s->regs, 0, sizeof(s->regs));

    s->regs[I2C_ULP_BLOCK][I2C_ULP_IR_RESETB_REG] = I2C_ULP_IR_RESETB_BIT;
    s->regs[I2C_ULP_BLOCK][I2C_ULP_DONE_REG] = I2C_ULP_DONE_MASK;
    s->regs[I2C_BBPLL_BLOCK][I2C_BBPLL_STATUS_REG] = I2C_BBPLL_DONE_MASK;
}

static void esp32s3_i2c_ana_mst_init(Object *obj)
{
    ESP32S3I2cAnaMstState *s = ESP32S3_I2C_ANA_MST(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s3_i2c_ana_mst_ops, s,
                          TYPE_ESP32S3_I2C_ANA_MST,
                          ESP32S3_I2C_ANA_MST_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);
}

static void esp32s3_i2c_ana_mst_realize(DeviceState *dev, Error **errp)
{
    esp32s3_i2c_ana_mst_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}

static void esp32s3_i2c_ana_mst_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = esp32s3_i2c_ana_mst_realize;
    rc->phases.hold = esp32s3_i2c_ana_mst_reset_hold;
}

static const TypeInfo esp32s3_i2c_ana_mst_info = {
    .name = TYPE_ESP32S3_I2C_ANA_MST,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S3I2cAnaMstState),
    .instance_init = esp32s3_i2c_ana_mst_init,
    .class_init = esp32s3_i2c_ana_mst_class_init,
};

static void esp32s3_i2c_ana_mst_register_types(void)
{
    type_register_static(&esp32s3_i2c_ana_mst_info);
}

type_init(esp32s3_i2c_ana_mst_register_types)

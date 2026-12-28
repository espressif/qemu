/*
 * ESP32-S31 Connectivity Subsystem (CNNT_SYS_REG and CNNT_PAD_CTRL)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/module.h"
#include "hw/irq.h"
#include "hw/sysbus.h"
#include "hw/misc/esp32s31_cnnt.h"

#define CNNT_SYS_VER_DATE_OFF           0x00
#define CNNT_SYS_CLK_EN_OFF             0x04
#define CNNT_SYS_SDMMC_MEM_LP_OFF       0x10
#define CNNT_SYS_USB_OTGHS_MEM_LP_OFF   0x14
#define CNNT_SYS_USB_DEV_MEM_LP_OFF     0x18
#define CNNT_SYS_GMAC_MEM_LP_OFF        0x1C
#define CNNT_SYS_SPRF_AUX_OFF           0x20
#define CNNT_SYS_SDPRF_AUX_OFF          0x24
#define CNNT_SYS_USB_CLK_CTRL_OFF       0x2C
#define CNNT_SYS_USB_OTG20_CTRL_OFF     0x30
#define CNNT_SYS_HP_USB_DEV_CTRL_OFF    0x34
#define CNNT_SYS_HP_SDMMC_CTRL_OFF      0x38
#define CNNT_SYS_HP_EMAC_CTRL_OFF       0x3C
#define CNNT_SYS_HP_EMAC_PTP_CTRL_OFF   0x54
#define CNNT_SYS_SPRAM_AUX_OFF          0x5C
#define CNNT_SYS_GMAC_CTRL0_OFF         0x60

#define CNNT_SDMMC_RST_EN               BIT(30)
#define CNNT_EMAC_RST_EN                BIT(1)
#define CNNT_EMAC_PTP_CLK_SEL           BIT(1)
#define CNNT_GMAC_MEM_PRDYN             BIT(12)

static const struct {
    hwaddr offset;
    uint32_t value;
} cnnt_sys_reset[] = {
    { CNNT_SYS_VER_DATE_OFF,        539298086U },
    { CNNT_SYS_CLK_EN_OFF,          38826240U },
    { CNNT_SYS_SDMMC_MEM_LP_OFF,    0x00000006U },
    { CNNT_SYS_USB_OTGHS_MEM_LP_OFF, 0x00000002U },
    { CNNT_SYS_USB_DEV_MEM_LP_OFF,  0x00000002U },
    { CNNT_SYS_GMAC_MEM_LP_OFF,     0x00000006U },
    { CNNT_SYS_SPRF_AUX_OFF,        8304U },
    { CNNT_SYS_SDPRF_AUX_OFF,       8304U },
    { CNNT_SYS_USB_CLK_CTRL_OFF,    (39U << 24) | (19U << 16) | (9U << 8) },
    { CNNT_SYS_USB_OTG20_CTRL_OFF,  0xE0800000U },
    { CNNT_SYS_HP_USB_DEV_CTRL_OFF, BIT(30) },
    { CNNT_SYS_SPRAM_AUX_OFF,       8304U },
    { CNNT_SYS_GMAC_CTRL0_OFF,      CNNT_GMAC_MEM_PRDYN },
};

static uint64_t esp32s31_cnnt_sys_read(void *opaque, hwaddr addr,
                                       unsigned int size)
{
    ESP32S31CnntState *s = ESP32S31_CNNT(opaque);

    if (addr < ESP32S31_CNNT_SYS_IO_SIZE) {
        return s->sys_regs[addr / 4];
    }
    return 0;
}

static void esp32s31_cnnt_sys_write(void *opaque, hwaddr addr, uint64_t value,
                                    unsigned int size)
{
    ESP32S31CnntState *s = ESP32S31_CNNT(opaque);
    uint32_t v = (uint32_t)value;

    if (addr >= ESP32S31_CNNT_SYS_IO_SIZE) {
        return;
    }

    uint32_t old = s->sys_regs[addr / 4];
    s->sys_regs[addr / 4] = v;

    switch (addr) {
    case CNNT_SYS_HP_SDMMC_CTRL_OFF:
        if ((v & CNNT_SDMMC_RST_EN) && !(old & CNNT_SDMMC_RST_EN)) {
            qemu_irq_pulse(s->sdmmc_rst);
        }
        break;
    case CNNT_SYS_HP_EMAC_CTRL_OFF:
        if ((v & CNNT_EMAC_RST_EN) && !(old & CNNT_EMAC_RST_EN)) {
            qemu_irq_pulse(s->emac_rst);
        }
        break;
    case CNNT_SYS_HP_EMAC_PTP_CTRL_OFF:
        if (s->ptp_clk_changed) {
            uint32_t hz = (v & CNNT_EMAC_PTP_CLK_SEL) ? 80000000U : 40000000U;
            s->ptp_clk_changed(s->ptp_clk_opaque, hz);
        }
        break;
    case CNNT_SYS_GMAC_CTRL0_OFF:
        /* Keep RO memory power-ready bit set */
        s->sys_regs[addr / 4] =
            (v & ~CNNT_GMAC_MEM_PRDYN) | CNNT_GMAC_MEM_PRDYN;
        if (s->phy_intf_changed) {
            s->phy_intf_changed(s->phy_intf_opaque, extract32(v, 2, 3));
        }
        break;
    default:
        break;
    }
}

static uint64_t esp32s31_cnnt_pad_read(void *opaque, hwaddr addr,
                                       unsigned int size)
{
    ESP32S31CnntState *s = ESP32S31_CNNT(opaque);

    if (addr < ESP32S31_CNNT_PAD_IO_SIZE) {
        return s->pad_regs[addr / 4];
    }
    return 0;
}

static void esp32s31_cnnt_pad_write(void *opaque, hwaddr addr, uint64_t value,
                                    unsigned int size)
{
    ESP32S31CnntState *s = ESP32S31_CNNT(opaque);

    if (addr < ESP32S31_CNNT_PAD_IO_SIZE) {
        s->pad_regs[addr / 4] = (uint32_t)value;
    }
}

static const MemoryRegionOps esp32s31_cnnt_sys_ops = {
    .read = esp32s31_cnnt_sys_read,
    .write = esp32s31_cnnt_sys_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static const MemoryRegionOps esp32s31_cnnt_pad_ops = {
    .read = esp32s31_cnnt_pad_read,
    .write = esp32s31_cnnt_pad_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_cnnt_reset_hold(Object *obj, ResetType type)
{
    ESP32S31CnntState *s = ESP32S31_CNNT(obj);

    memset(s->sys_regs, 0, sizeof(s->sys_regs));
    for (size_t i = 0; i < ARRAY_SIZE(cnnt_sys_reset); i++) {
        s->sys_regs[cnnt_sys_reset[i].offset / 4] = cnnt_sys_reset[i].value;
    }
    memset(s->pad_regs, 0, sizeof(s->pad_regs));
}

static void esp32s31_cnnt_init(Object *obj)
{
    ESP32S31CnntState *s = ESP32S31_CNNT(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->sys_iomem, obj, &esp32s31_cnnt_sys_ops, s,
                          TYPE_ESP32S31_CNNT ".sys", ESP32S31_CNNT_SYS_IO_SIZE);
    memory_region_init_io(&s->pad_iomem, obj, &esp32s31_cnnt_pad_ops, s,
                          TYPE_ESP32S31_CNNT ".pad", ESP32S31_CNNT_PAD_IO_SIZE);

    sysbus_init_mmio(sbd, &s->sys_iomem);
    sysbus_init_mmio(sbd, &s->pad_iomem);

    qdev_init_gpio_out_named(DEVICE(s), &s->emac_rst,
                             ESP32S31_CNNT_EMAC_RST_GPIO, 1);
    qdev_init_gpio_out_named(DEVICE(s), &s->sdmmc_rst,
                             ESP32S31_CNNT_SDMMC_RST_GPIO, 1);
}

static void esp32s31_cnnt_class_init(ObjectClass *klass, void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    rc->phases.hold = esp32s31_cnnt_reset_hold;
}

static const TypeInfo esp32s31_cnnt_info = {
    .name = TYPE_ESP32S31_CNNT,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31CnntState),
    .instance_init = esp32s31_cnnt_init,
    .class_init = esp32s31_cnnt_class_init,
};

static void esp32s31_cnnt_register_types(void)
{
    type_register_static(&esp32s31_cnnt_info);
}

type_init(esp32s31_cnnt_register_types)

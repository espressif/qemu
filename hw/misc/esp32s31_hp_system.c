/*
 * ESP32-S31 HP_SYSTEM and HP_ALIVE_SYS
 *
 * Region 0 (DR_REG_HP_SYS_BASE): CPU_INT_FROM_CPU_0..3 software IRQs,
 * CPU_CORESTALLED_ST, and RW register backing (including ECC_MEM_LP_CTRL
 * which ecc_ll_power_up verifies via ESP_FAULT_ASSERT).
 * Region 1 (DR_REG_HP_ALIVE_SYS_BASE): RW register backing for always-on
 * HP clock gate controls (HP_CLK_CTRL, etc.).
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/irq.h"
#include "hw/misc/esp32s31_hp_system.h"

#define HP_SYSTEM_VER_DATE_OFF       0x000
#define HP_SYSTEM_VER_DATE_RESET     0x20250402U
#define HP_SYSTEM_PRDYN_ST_OFF       0x1E8
#define HP_SYSTEM_PRDYN_ST_RESET     0x000FD7DAU
#define HP_ALIVE_SYS_CLK_CTRL_OFF    0x000
#define HP_ALIVE_SYS_CLK_CTRL_RESET  0xFFFE0000U

static uint64_t esp32s31_hp_system_read(void *opaque, hwaddr addr,
                                        unsigned int size)
{
    ESP32S31HpSystemState *s = ESP32S31_HP_SYSTEM(opaque);

    if (addr >= ESP32S31_HP_SYSTEM_FROM_CPU_OFF &&
        addr < ESP32S31_HP_SYSTEM_FROM_CPU_OFF +
               ESP32S31_HP_SYSTEM_CPU_INTR_COUNT * 4) {
        uint32_t idx = (addr - ESP32S31_HP_SYSTEM_FROM_CPU_OFF) / 4;
        return (s->levels >> idx) & 1;
    }
    if (addr == ESP32S31_HP_SYSTEM_CORESTALLED_OFF) {
        return s->core_stalled_mask;
    }
    if (addr < ESP32S31_HP_SYSTEM_IO_SIZE) {
        return s->regs[addr / 4];
    }
    return 0;
}

static void esp32s31_hp_system_write(void *opaque, hwaddr addr, uint64_t value,
                                     unsigned int size)
{
    ESP32S31HpSystemState *s = ESP32S31_HP_SYSTEM(opaque);

    if (addr >= ESP32S31_HP_SYSTEM_FROM_CPU_OFF &&
        addr < ESP32S31_HP_SYSTEM_FROM_CPU_OFF +
               ESP32S31_HP_SYSTEM_CPU_INTR_COUNT * 4) {
        uint32_t idx = (addr - ESP32S31_HP_SYSTEM_FROM_CPU_OFF) / 4;
        if (value & 1) {
            s->levels |= BIT(idx);
            qemu_set_irq(s->irqs[idx], 1);
        } else {
            s->levels &= ~BIT(idx);
            qemu_set_irq(s->irqs[idx], 0);
        }
        return;
    }
    if (addr == ESP32S31_HP_SYSTEM_CORESTALLED_OFF) {
        return;
    }
    if (addr < ESP32S31_HP_SYSTEM_IO_SIZE) {
        s->regs[addr / 4] = (uint32_t)value;
    }
}

static const MemoryRegionOps esp32s31_hp_system_ops = {
    .read = esp32s31_hp_system_read,
    .write = esp32s31_hp_system_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t esp32s31_hp_alive_read(void *opaque, hwaddr addr,
                                       unsigned int size)
{
    ESP32S31HpSystemState *s = ESP32S31_HP_SYSTEM(opaque);

    if (addr < ESP32S31_HP_ALIVE_SYS_IO_SIZE) {
        return s->alive_regs[addr / 4];
    }
    return 0;
}

static void esp32s31_hp_alive_write(void *opaque, hwaddr addr, uint64_t value,
                                    unsigned int size)
{
    ESP32S31HpSystemState *s = ESP32S31_HP_SYSTEM(opaque);

    if (addr < ESP32S31_HP_ALIVE_SYS_IO_SIZE) {
        s->alive_regs[addr / 4] = (uint32_t)value;
    }
}

static const MemoryRegionOps esp32s31_hp_alive_ops = {
    .read = esp32s31_hp_alive_read,
    .write = esp32s31_hp_alive_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_hp_system_reset_hold(Object *obj, ResetType type)
{
    ESP32S31HpSystemState *s = ESP32S31_HP_SYSTEM(obj);

    memset(s->regs, 0, sizeof(s->regs));
    s->regs[HP_SYSTEM_VER_DATE_OFF / 4] = HP_SYSTEM_VER_DATE_RESET;
    s->regs[HP_SYSTEM_PRDYN_ST_OFF / 4] = HP_SYSTEM_PRDYN_ST_RESET;
    memset(s->alive_regs, 0, sizeof(s->alive_regs));
    s->alive_regs[HP_ALIVE_SYS_CLK_CTRL_OFF / 4] = HP_ALIVE_SYS_CLK_CTRL_RESET;
    s->levels = 0;
    s->core_stalled_mask = 0;
    for (int i = 0; i < ESP32S31_HP_SYSTEM_CPU_INTR_COUNT; i++) {
        qemu_irq_lower(s->irqs[i]);
    }
}

static void esp32s31_hp_system_init(Object *obj)
{
    ESP32S31HpSystemState *s = ESP32S31_HP_SYSTEM(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s31_hp_system_ops, s,
                          TYPE_ESP32S31_HP_SYSTEM, ESP32S31_HP_SYSTEM_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    memory_region_init_io(&s->alive_iomem, obj, &esp32s31_hp_alive_ops, s,
                          TYPE_ESP32S31_HP_SYSTEM ".alive",
                          ESP32S31_HP_ALIVE_SYS_IO_SIZE);
    sysbus_init_mmio(sbd, &s->alive_iomem);

    for (int i = 0; i < ESP32S31_HP_SYSTEM_CPU_INTR_COUNT; i++) {
        sysbus_init_irq(sbd, &s->irqs[i]);
    }
}

static void esp32s31_hp_system_class_init(ObjectClass *klass, void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    rc->phases.hold = esp32s31_hp_system_reset_hold;
}

static const TypeInfo esp32s31_hp_system_info = {
    .name = TYPE_ESP32S31_HP_SYSTEM,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31HpSystemState),
    .instance_init = esp32s31_hp_system_init,
    .class_init = esp32s31_hp_system_class_init,
};

static void esp32s31_hp_system_register_types(void)
{
    type_register_static(&esp32s31_hp_system_info);
}

type_init(esp32s31_hp_system_register_types)

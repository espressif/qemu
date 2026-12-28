/*
 * ESP32-S31 PSRAM MSPI (SPI_MEM_S) controller emulation
 *
 * Provides the 64 MB cached PSRAM window at 0x50000000 and accepts MMU table
 * programming. AXI FIFO status bits read idle.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/misc/esp32s31_psram_mem.h"

#define A_S31_PSRAM_CMD                     0x000
#define A_S31_PSRAM_SMEM_AXI_ADDR_CTRL      0x178
#define A_S31_PSRAM_TIMING_CALI             0x180
#define A_S31_PSRAM_MMU_ITEM_CONTENT        0x37C
#define A_S31_PSRAM_MMU_ITEM_INDEX          0x380
#define A_S31_PSRAM_MMU_POWER_CTRL          0x384

#define S31_PSRAM_AXI_IDLE_BITS             0xFC000000
#define S31_PSRAM_TIMING_CLK_ENA            (1U << 0)
#define S31_PSRAM_MMU_POWER_CTRL_RESET      0x13200000

/* SPIMEM3 (DR_REG_PSRAM_MSPI1_BASE) registers for Octal PSRAM commands */
#define A_S31_MSPI1_CMD                     0x000
#define A_S31_MSPI1_ADDR                    0x004
#define A_S31_MSPI1_USER                    0x018
#define A_S31_MSPI1_USER2                   0x020
#define A_S31_MSPI1_MOSI_DLEN               0x024
#define A_S31_MSPI1_MISO_DLEN               0x028
#define A_S31_MSPI1_W0                      0x058

#define S31_MSPI1_CMD_USR                   (1U << 18)
#define S31_MSPI1_USER_MOSI                 (1U << 27)
#define S31_MSPI1_USER_MISO                 (1U << 28)

#define AP_OCT_PSRAM_SYNC_READ              0x0000
#define AP_OCT_PSRAM_BURST_READ             0x2020
#define AP_OCT_PSRAM_REG_READ               0x4040
#define AP_OCT_PSRAM_SYNC_WRITE             0x8080
#define AP_OCT_PSRAM_BURST_WRITE            0xA0A0
#define AP_OCT_PSRAM_REG_WRITE              0xC0C0

static uint64_t esp32s31_psram_mem_read(void *opaque, hwaddr addr,
                                        unsigned int size)
{
    ESP32S31PsramMemState *s = ESP32S31_PSRAM_MEM(opaque);

    switch (addr) {
    case A_S31_PSRAM_CMD:
        return 0;

    case A_S31_PSRAM_SMEM_AXI_ADDR_CTRL:
        return S31_PSRAM_AXI_IDLE_BITS;

    case A_S31_PSRAM_TIMING_CALI:
        return S31_PSRAM_TIMING_CLK_ENA;

    case A_S31_PSRAM_MMU_ITEM_CONTENT:
        if (s->mmu_item_index < ESP32S31_MMU_ENTRY_COUNT) {
            return s->mmu_entries[s->mmu_item_index];
        }
        return 0;

    case A_S31_PSRAM_MMU_ITEM_INDEX:
        return s->mmu_item_index;

    case A_S31_PSRAM_MMU_POWER_CTRL:
        return s->mmu_power_ctrl;

    default:
        return 0;
    }
}

static void esp32s31_psram_mem_write(void *opaque, hwaddr addr, uint64_t value,
                                     unsigned int size)
{
    ESP32S31PsramMemState *s = ESP32S31_PSRAM_MEM(opaque);

    switch (addr) {
    case A_S31_PSRAM_MMU_ITEM_INDEX:
        s->mmu_item_index = (uint32_t)value;
        break;

    case A_S31_PSRAM_MMU_ITEM_CONTENT:
        if (s->mmu_item_index < ESP32S31_MMU_ENTRY_COUNT) {
            s->mmu_entries[s->mmu_item_index] = (uint32_t)value;
        }
        break;

    case A_S31_PSRAM_MMU_POWER_CTRL:
        s->mmu_power_ctrl = (uint32_t)value;
        break;

    default:
        break;
    }
}

static const MemoryRegionOps esp32s31_psram_mem_ops = {
    .read = esp32s31_psram_mem_read,
    .write = esp32s31_psram_mem_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_psram_mspi1_exec(ESP32S31PsramMemState *s)
{
    uint16_t cmd = s->mspi1_regs[A_S31_MSPI1_USER2 / 4] & 0xFFFFU;
    uint32_t addr = s->mspi1_regs[A_S31_MSPI1_ADDR / 4];
    uint32_t user = s->mspi1_regs[A_S31_MSPI1_USER / 4];
    uint32_t mosi_len = 0;
    uint32_t miso_len = 0;
    uint8_t *wbuf = (uint8_t *)&s->mspi1_regs[A_S31_MSPI1_W0 / 4];
    uint8_t *ram = memory_region_get_ram_ptr(&s->psram);

    if (user & S31_MSPI1_USER_MOSI) {
        uint32_t dlen = s->mspi1_regs[A_S31_MSPI1_MOSI_DLEN / 4] & 0x3FFU;
        mosi_len = (dlen + 8) / 8;
        if (mosi_len > 64) {
            mosi_len = 64;
        }
    }
    if (user & S31_MSPI1_USER_MISO) {
        uint32_t dlen = s->mspi1_regs[A_S31_MSPI1_MISO_DLEN / 4] & 0x3FFU;
        miso_len = (dlen + 8) / 8;
        if (miso_len > 64) {
            miso_len = 64;
        }
    }

    switch (cmd) {
    case AP_OCT_PSRAM_REG_READ: {
        uint32_t reg = (addr < sizeof(s->mode_regs)) ? addr
                                                     : ((addr >> 24) & 0xFU);
        for (uint32_t i = 0; i < miso_len; i++) {
            wbuf[i] = s->mode_regs[(reg + i) & 0xFU];
        }
        break;
    }
    case AP_OCT_PSRAM_REG_WRITE: {
        uint32_t reg = (addr < sizeof(s->mode_regs)) ? addr
                                                     : ((addr >> 24) & 0xFU);
        for (uint32_t i = 0; i < mosi_len; i++) {
            uint32_t idx = (reg + i) & 0xFU;
            /* Keep MR1 (vendor ID) and MR2 (density/KGD) read-only */
            if (idx != 1 && idx != 2) {
                s->mode_regs[idx] = wbuf[i];
            }
        }
        break;
    }
    case AP_OCT_PSRAM_SYNC_WRITE:
    case AP_OCT_PSRAM_BURST_WRITE:
        if (ram) {
            for (uint32_t i = 0; i < mosi_len; i++) {
                ram[(addr + i) & (ESP32S31_PSRAM_WINDOW_SIZE - 1)] = wbuf[i];
            }
        }
        break;
    case AP_OCT_PSRAM_SYNC_READ:
    case AP_OCT_PSRAM_BURST_READ:
        if (ram) {
            for (uint32_t i = 0; i < miso_len; i++) {
                wbuf[i] = ram[(addr + i) & (ESP32S31_PSRAM_WINDOW_SIZE - 1)];
            }
        }
        break;
    default:
        break;
    }
}

static uint64_t esp32s31_psram_mspi1_read(void *opaque, hwaddr addr,
                                          unsigned int size)
{
    ESP32S31PsramMemState *s = ESP32S31_PSRAM_MEM(opaque);

    if (addr == A_S31_MSPI1_CMD) {
        return 0;
    }
    if (addr < sizeof(s->mspi1_regs)) {
        return s->mspi1_regs[addr / 4];
    }
    return 0;
}

static void esp32s31_psram_mspi1_write(void *opaque, hwaddr addr,
                                       uint64_t value, unsigned int size)
{
    ESP32S31PsramMemState *s = ESP32S31_PSRAM_MEM(opaque);
    uint32_t v = (uint32_t)value;

    if (addr == A_S31_MSPI1_CMD) {
        if (v & S31_MSPI1_CMD_USR) {
            esp32s31_psram_mspi1_exec(s);
        }
        return;
    }
    if (addr < sizeof(s->mspi1_regs)) {
        s->mspi1_regs[addr / 4] = v;
    }
}

static const MemoryRegionOps esp32s31_psram_mspi1_ops = {
    .read = esp32s31_psram_mspi1_read,
    .write = esp32s31_psram_mspi1_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_psram_mem_reset_hold(Object *obj, ResetType type)
{
    ESP32S31PsramMemState *s = ESP32S31_PSRAM_MEM(obj);

    s->mmu_item_index = 0;
    memset(s->mmu_entries, 0, sizeof(s->mmu_entries));
    s->mmu_power_ctrl = S31_PSRAM_MMU_POWER_CTRL_RESET;
    memset(s->mspi1_regs, 0, sizeof(s->mspi1_regs));
    memset(s->mode_regs, 0, sizeof(s->mode_regs));
    /* AP Memory Octal PSRAM: vendor=0x0D (AP), KGD=6 (Pass), 32 MB */
    s->mode_regs[1] = 0x0D;
    s->mode_regs[2] = (6U << 5) | 0x07U;
    s->mode_regs[3] = 0x10;
    s->mode_regs[8] = 0x03;
}

static void esp32s31_psram_mem_realize(DeviceState *dev, Error **errp)
{
    ESP32S31PsramMemState *s = ESP32S31_PSRAM_MEM(dev);

    memory_region_init_ram(&s->psram, OBJECT(dev), "esp32s31.psram",
                           ESP32S31_PSRAM_WINDOW_SIZE, &error_abort);
}

static void esp32s31_psram_mem_init(Object *obj)
{
    ESP32S31PsramMemState *s = ESP32S31_PSRAM_MEM(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s31_psram_mem_ops, s,
                          TYPE_ESP32S31_PSRAM_MEM, ESP32S31_PSRAM_MEM_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    memory_region_init_io(&s->mspi1_iomem, obj, &esp32s31_psram_mspi1_ops, s,
                          TYPE_ESP32S31_PSRAM_MEM ".mspi1",
                          ESP32S31_PSRAM_MEM_IO_SIZE);
    sysbus_init_mmio(sbd, &s->mspi1_iomem);

    s->mmu_power_ctrl = S31_PSRAM_MMU_POWER_CTRL_RESET;
}

static void esp32s31_psram_mem_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = esp32s31_psram_mem_realize;
    rc->phases.hold = esp32s31_psram_mem_reset_hold;
}

static const TypeInfo esp32s31_psram_mem_info = {
    .name = TYPE_ESP32S31_PSRAM_MEM,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31PsramMemState),
    .instance_init = esp32s31_psram_mem_init,
    .class_init = esp32s31_psram_mem_class_init,
};

static void esp32s31_psram_mem_register_types(void)
{
    type_register_static(&esp32s31_psram_mem_info);
}

type_init(esp32s31_psram_mem_register_types)

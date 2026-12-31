/*
 * ESP32-S31 SPI_MEM (SPI0 / flash MSPI) controller emulation
 *
 * Models the AXI FIFO idle status and the configurable-page-size flash MMU
 * (256/128/64/32 KB selected by SPI_MEM_C_MMU_POWER_CTRL[4:3], default 32 KB
 * under ESP-IDF).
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
#include "hw/sysbus.h"
#include "hw/misc/esp32s31_spi_mem.h"
#include "sysemu/block-backend.h"
#include "exec/memory.h"

#define A_S31_SPI_MEM_CMD                   0x000
#define A_S31_SPI_MEM_SMEM_AXI_ADDR_CTRL    0x178
#define A_S31_SPI_MEM_TIMING_CALI           0x180
#define A_S31_SPI_MEM_MMU_ITEM_CONTENT      0x37C
#define A_S31_SPI_MEM_MMU_ITEM_INDEX        0x380
#define A_S31_SPI_MEM_MMU_POWER_CTRL        0x384
#define A_S31_SPI_MEM_DATE                  0x3FC

/* ALL_FIFO_EMPTY and the five AFIFO *_EMPTY bits, RO=1 out of reset */
#define S31_SPI_MEM_AXI_IDLE_BITS           0xFC000000
#define S31_SPI_MEM_TIMING_CLK_ENA          (1U << 0)
/* AUX_CTRL default 4896 (0x1320) at [29:16], verified on silicon */
#define S31_SPI_MEM_MMU_POWER_CTRL_RESET    0x13200000
#define S31_SPI_MEM_DATE_VALUE              38834224

static uint32_t esp32s31_spi_mem_page_size(const ESP32S31SpiMemState *s)
{
    /* 0: 256 KB, 1: 128 KB, 2: 64 KB, 3: 32 KB */
    const uint32_t code = extract32(s->mmu_power_ctrl, 3, 2);
    return (256 * 1024) >> code;
}

static void esp32s31_spi_mem_load_page(ESP32S31SpiMemState *s,
                                       uint32_t entry_index, uint32_t mmu_val)
{
    if (!s->flash_blk || !s->flash_win_mr) {
        return;
    }

    const uint32_t page_size = esp32s31_spi_mem_page_size(s);
    const uint64_t virtual_offset = (uint64_t)entry_index * page_size;
    const uint64_t win_size = memory_region_size(s->flash_win_mr);

    if (virtual_offset + page_size > win_size) {
        return;
    }

    uint8_t *window = (uint8_t *)memory_region_get_ram_ptr(s->flash_win_mr) +
                      virtual_offset;

    if (mmu_val & S31_MMU_VALID_BIT) {
        const uint64_t phys_off =
            (uint64_t)(mmu_val & S31_MMU_PAGE_NUM_MASK) * page_size;
        const int64_t blk_len = blk_getlength(s->flash_blk);

        if (blk_len > 0 && phys_off < (uint64_t)blk_len) {
            const uint32_t avail = MIN((uint64_t)page_size,
                                       (uint64_t)blk_len - phys_off);
            /* Drain in-flight m25p80 async writes before reading flash. */
            blk_drain(s->flash_blk);
            blk_pread(s->flash_blk, phys_off, avail, window, 0);
            if (avail < page_size) {
                memset(window + avail, 0xFF, page_size - avail);
            }
        } else {
            memset(window, 0xFF, page_size);
        }
    } else {
        uint32_t *words = (uint32_t *)window;
        for (uint32_t i = 0; i < page_size / sizeof(uint32_t); i++) {
            words[i] = 0xDEADBEEF;
        }
    }

    /* Flush the rom_device page so TCG invalidates stale translation blocks. */
    memory_region_flush_rom_device(s->flash_win_mr, virtual_offset, page_size);
}

static uint64_t esp32s31_spi_mem_read(void *opaque, hwaddr addr,
                                      unsigned int size)
{
    ESP32S31SpiMemState *s = ESP32S31_SPI_MEM(opaque);

    switch (addr) {
    case A_S31_SPI_MEM_CMD:
        return 0;

    case A_S31_SPI_MEM_SMEM_AXI_ADDR_CTRL:
        return S31_SPI_MEM_AXI_IDLE_BITS;

    case A_S31_SPI_MEM_TIMING_CALI:
        return S31_SPI_MEM_TIMING_CLK_ENA;

    case A_S31_SPI_MEM_MMU_ITEM_CONTENT:
        if (s->mmu_item_index < ESP32S31_MMU_ENTRY_COUNT) {
            return s->mmu_entries[s->mmu_item_index];
        }
        return 0;

    case A_S31_SPI_MEM_MMU_ITEM_INDEX:
        return s->mmu_item_index;

    case A_S31_SPI_MEM_MMU_POWER_CTRL:
        return s->mmu_power_ctrl;

    case A_S31_SPI_MEM_DATE:
        return S31_SPI_MEM_DATE_VALUE;

    default:
        return 0;
    }
}

static void esp32s31_spi_mem_write(void *opaque, hwaddr addr, uint64_t value,
                                   unsigned int size)
{
    ESP32S31SpiMemState *s = ESP32S31_SPI_MEM(opaque);

    switch (addr) {
    case A_S31_SPI_MEM_MMU_ITEM_INDEX:
        s->mmu_item_index = (uint32_t)value;
        break;

    case A_S31_SPI_MEM_MMU_ITEM_CONTENT:
        if (s->mmu_item_index < ESP32S31_MMU_ENTRY_COUNT) {
            s->mmu_entries[s->mmu_item_index] = (uint32_t)value;
            esp32s31_spi_mem_load_page(s, s->mmu_item_index, (uint32_t)value);
        }
        break;

    case A_S31_SPI_MEM_MMU_POWER_CTRL: {
        const uint32_t old_code = extract32(s->mmu_power_ctrl, 3, 2);
        s->mmu_power_ctrl = (uint32_t)value;
        if (extract32(s->mmu_power_ctrl, 3, 2) != old_code) {
            for (uint32_t i = 0; i < ESP32S31_MMU_ENTRY_COUNT; i++) {
                if (s->mmu_entries[i] & S31_MMU_VALID_BIT) {
                    esp32s31_spi_mem_load_page(s, i, s->mmu_entries[i]);
                }
            }
        }
        break;
    }

    default:
        break;
    }
}

static const MemoryRegionOps esp32s31_spi_mem_ops = {
    .read = esp32s31_spi_mem_read,
    .write = esp32s31_spi_mem_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s31_spi_mem_reset_hold(Object *obj, ResetType type)
{
    ESP32S31SpiMemState *s = ESP32S31_SPI_MEM(obj);

    s->mmu_item_index = 0;
    memset(s->mmu_entries, 0, sizeof(s->mmu_entries));
    s->mmu_power_ctrl = S31_SPI_MEM_MMU_POWER_CTRL_RESET;
}

static void esp32s31_spi_mem_init(Object *obj)
{
    ESP32S31SpiMemState *s = ESP32S31_SPI_MEM(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s31_spi_mem_ops, s,
                          TYPE_ESP32S31_SPI_MEM, ESP32S31_SPI_MEM_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    s->mmu_power_ctrl = S31_SPI_MEM_MMU_POWER_CTRL_RESET;
}

static void esp32s31_spi_mem_class_init(ObjectClass *klass, void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    rc->phases.hold = esp32s31_spi_mem_reset_hold;
}

static const TypeInfo esp32s31_spi_mem_info = {
    .name = TYPE_ESP32S31_SPI_MEM,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31SpiMemState),
    .instance_init = esp32s31_spi_mem_init,
    .class_init = esp32s31_spi_mem_class_init,
};

static void esp32s31_spi_mem_register_types(void)
{
    type_register_static(&esp32s31_spi_mem_info);
}

type_init(esp32s31_spi_mem_register_types)

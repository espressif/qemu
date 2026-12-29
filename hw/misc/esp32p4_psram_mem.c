/*
 * ESP32-P4 PSRAM MSPI (SPI_MEM_S / SPI1_MEM_S) controller emulation
 *
 * Translates accesses in the 64 MB PSRAM window (0x48000000 and its
 * non-cacheable alias at 0x88000000) through the 1024-entry PSRAM MMU table
 * into a 32 MB AP Memory Hex-PSRAM backing store, and handles MSPI1
 * (SPIMEM3) user commands for mode-register detection and data transfers.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "exec/address-spaces.h"
#include "hw/sysbus.h"
#include "hw/misc/esp32p4_psram_mem.h"

/* SPIMEM2 (DR_REG_PSRAM_MSPI0_BASE) registers */
#define A_P4_PSRAM_CMD                  0x000
#define A_P4_PSRAM_INT_ENA              0x0C0
#define A_P4_PSRAM_INT_CLR              0x0C4
#define A_P4_PSRAM_INT_RAW              0x0C8
#define A_P4_PSRAM_INT_ST               0x0CC
#define A_P4_PSRAM_SMEM_AXI_ADDR_CTRL   0x178
#define A_P4_PSRAM_TIMING_CALI          0x180
#define A_P4_PSRAM_MMU_ITEM_CONTENT     0x37C
#define A_P4_PSRAM_MMU_ITEM_INDEX       0x380
#define A_P4_PSRAM_MMU_POWER_CTRL       0x384

#define P4_PSRAM_AXI_IDLE_BITS          0xFC000000U
#define P4_PSRAM_TIMING_CLK_ENA         (1U << 0)
/* AUX_CTRL=0x1320 (bits 29:16), MMU_MEM_FORCE_PU=1 (bit 2) */
#define P4_PSRAM_MMU_POWER_CTRL_RESET   0x13200004U

/* SPIMEM3 (DR_REG_PSRAM_MSPI1_BASE) registers for Hex-PSRAM commands */
#define A_P4_MSPI1_CMD                  0x000
#define A_P4_MSPI1_ADDR                 0x004
#define A_P4_MSPI1_USER                 0x018
#define A_P4_MSPI1_USER2                0x020
#define A_P4_MSPI1_MOSI_DLEN            0x024
#define A_P4_MSPI1_MISO_DLEN            0x028
#define A_P4_MSPI1_MISC                 0x034
#define A_P4_MSPI1_W0                   0x058

#define P4_MSPI1_CMD_USR                (1U << 18)
#define P4_MSPI1_USER_MISO_HIGHPART     (1U << 24)
#define P4_MSPI1_USER_MOSI_HIGHPART     (1U << 25)
#define P4_MSPI1_USER_MOSI              (1U << 27)
#define P4_MSPI1_USER_MISO              (1U << 28)
#define P4_MSPI1_MISC_CS1_DIS           (1U << 1)

/* AP Memory Hex-PSRAM OPI DTR commands (IDF esp_psram_impl_ap_hex.c) */
#define AP_HEX_PSRAM_SYNC_READ          0x0000
#define AP_HEX_PSRAM_BURST_READ         0x2020
#define AP_HEX_PSRAM_REG_READ           0x4040
#define AP_HEX_PSRAM_SYNC_WRITE         0x8080
#define AP_HEX_PSRAM_BURST_WRITE        0xA0A0
#define AP_HEX_PSRAM_REG_WRITE          0xC0C0

static uint32_t esp32p4_psram_mem_page_size(ESP32P4PsramMemState *s)
{
    uint32_t code = (s->mmu_power_ctrl >> 3) & 3U;

    switch (code) {
    case 0:
        return 64 * KiB;
    case 1:
        return 32 * KiB;
    case 2:
        return 16 * KiB;
    case 3:
        return 8 * KiB;
    default:
        return 64 * KiB;
    }
}

static void esp32p4_psram_mem_invalidate_range(ESP32P4PsramMemState *s,
                                               hwaddr iova, hwaddr size)
{
    IOMMUTLBEvent event = {
        .type = IOMMU_NOTIFIER_UNMAP,
        .entry = {
            .target_as = &address_space_memory,
            .iova = iova,
            .translated_addr = 0,
            .addr_mask = size - 1,
            .perm = IOMMU_NONE,
        },
    };
    memory_region_notify_iommu(&s->iommu, 0, event);
}

static uint64_t esp32p4_psram_mem_read(void *opaque, hwaddr addr,
                                       unsigned int size)
{
    ESP32P4PsramMemState *s = ESP32P4_PSRAM_MEM(opaque);

    switch (addr) {
    case A_P4_PSRAM_CMD:
    case A_P4_PSRAM_INT_CLR:
        return 0;

    case A_P4_PSRAM_INT_ST:
        return s->mspi0_regs[A_P4_PSRAM_INT_RAW / 4] &
               s->mspi0_regs[A_P4_PSRAM_INT_ENA / 4];

    case A_P4_PSRAM_SMEM_AXI_ADDR_CTRL:
        return P4_PSRAM_AXI_IDLE_BITS;

    case A_P4_PSRAM_MMU_ITEM_CONTENT:
        if (s->mmu_item_index < ESP32P4_MMU_ENTRY_COUNT) {
            return s->mmu_entries[s->mmu_item_index];
        }
        return 0;

    case A_P4_PSRAM_MMU_ITEM_INDEX:
        return s->mmu_item_index;

    case A_P4_PSRAM_MMU_POWER_CTRL:
        return s->mmu_power_ctrl;

    default:
        if (addr < sizeof(s->mspi0_regs)) {
            return s->mspi0_regs[addr / 4];
        }
        return 0;
    }
}

static void esp32p4_psram_mem_write(void *opaque, hwaddr addr, uint64_t value,
                                    unsigned int size)
{
    ESP32P4PsramMemState *s = ESP32P4_PSRAM_MEM(opaque);
    uint32_t wval = (uint32_t)value;

    switch (addr) {
    case A_P4_PSRAM_INT_CLR:
        s->mspi0_regs[A_P4_PSRAM_INT_RAW / 4] &= ~wval;
        break;

    case A_P4_PSRAM_MMU_ITEM_INDEX:
        s->mmu_item_index = wval;
        break;

    case A_P4_PSRAM_MMU_ITEM_CONTENT:
        if (s->mmu_item_index < ESP32P4_MMU_ENTRY_COUNT) {
            uint32_t page_size = esp32p4_psram_mem_page_size(s);
            hwaddr iova = (hwaddr)s->mmu_item_index * page_size;
            s->mmu_entries[s->mmu_item_index] = wval;
            if (iova + page_size <= ESP32P4_PSRAM_WINDOW_SIZE) {
                esp32p4_psram_mem_invalidate_range(s, iova, page_size);
            }
        }
        break;

    case A_P4_PSRAM_MMU_POWER_CTRL: {
        uint32_t old_page_size = esp32p4_psram_mem_page_size(s);
        s->mmu_power_ctrl = wval;
        if (esp32p4_psram_mem_page_size(s) != old_page_size) {
            esp32p4_psram_mem_invalidate_range(s, 0, ESP32P4_PSRAM_WINDOW_SIZE);
        }
        break;
    }

    default:
        if (addr < sizeof(s->mspi0_regs)) {
            s->mspi0_regs[addr / 4] = wval;
        }
        break;
    }
}

static const MemoryRegionOps esp32p4_psram_mem_ops = {
    .read = esp32p4_psram_mem_read,
    .write = esp32p4_psram_mem_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32p4_psram_mspi1_exec(ESP32P4PsramMemState *s)
{
    uint16_t cmd = s->mspi1_regs[A_P4_MSPI1_USER2 / 4] & 0xFFFFU;
    uint32_t addr = s->mspi1_regs[A_P4_MSPI1_ADDR / 4];
    uint32_t user = s->mspi1_regs[A_P4_MSPI1_USER / 4];
    uint32_t mosi_len = 0;
    uint32_t miso_len = 0;
    uint8_t *wbuf = (uint8_t *)&s->mspi1_regs[A_P4_MSPI1_W0 / 4];
    uint8_t *txbuf = (user & P4_MSPI1_USER_MOSI_HIGHPART) ? wbuf + 32 : wbuf;
    uint8_t *rxbuf = (user & P4_MSPI1_USER_MISO_HIGHPART) ? wbuf + 32 : wbuf;
    uint32_t tx_max = (user & P4_MSPI1_USER_MOSI_HIGHPART) ? 32 : 64;
    uint32_t rx_max = (user & P4_MSPI1_USER_MISO_HIGHPART) ? 32 : 64;
    uint8_t *ram = memory_region_get_ram_ptr(&s->psram);

    if (user & P4_MSPI1_USER_MOSI) {
        uint32_t dlen = s->mspi1_regs[A_P4_MSPI1_MOSI_DLEN / 4] & 0x3FFU;
        mosi_len = MIN((dlen + 8) / 8, tx_max);
    }
    if (user & P4_MSPI1_USER_MISO) {
        uint32_t dlen = s->mspi1_regs[A_P4_MSPI1_MISO_DLEN / 4] & 0x3FFU;
        miso_len = MIN((dlen + 8) / 8, rx_max);
    }

    switch (cmd) {
    case AP_HEX_PSRAM_REG_READ: {
        uint32_t reg = (addr < sizeof(s->mode_regs)) ? addr
                                                     : ((addr >> 24) & 0xFU);
        for (uint32_t i = 0; i < miso_len; i++) {
            rxbuf[i] = s->mode_regs[(reg + i) & 0xFU];
        }
        break;
    }
    case AP_HEX_PSRAM_REG_WRITE: {
        uint32_t reg = (addr < sizeof(s->mode_regs)) ? addr
                                                     : ((addr >> 24) & 0xFU);
        for (uint32_t i = 0; i < mosi_len; i++) {
            uint32_t idx = (reg + i) & 0xFU;
            /* Keep MR1 (vendor ID) and MR2 (density/KGD) read-only */
            if (idx != 1 && idx != 2) {
                s->mode_regs[idx] = txbuf[i];
            }
        }
        break;
    }
    case AP_HEX_PSRAM_SYNC_WRITE:
    case AP_HEX_PSRAM_BURST_WRITE:
        if (ram && mosi_len > 0) {
            uint32_t mask = ESP32P4_PSRAM_SIZE - 1;
            uint32_t start = addr & mask;
            uint32_t first = MIN(mosi_len, ESP32P4_PSRAM_SIZE - start);
            memcpy(ram + start, txbuf, first);
            memory_region_set_dirty(&s->psram, start, first);
            if (first < mosi_len) {
                uint32_t rem = mosi_len - first;
                memcpy(ram, txbuf + first, rem);
                memory_region_set_dirty(&s->psram, 0, rem);
            }
        }
        break;
    case AP_HEX_PSRAM_SYNC_READ:
    case AP_HEX_PSRAM_BURST_READ:
        if (ram && miso_len > 0) {
            uint32_t mask = ESP32P4_PSRAM_SIZE - 1;
            for (uint32_t i = 0; i < miso_len; i++) {
                rxbuf[i] = ram[(addr + i) & mask];
            }
        }
        break;
    default:
        break;
    }
}

static uint64_t esp32p4_psram_mspi1_read(void *opaque, hwaddr addr,
                                         unsigned int size)
{
    ESP32P4PsramMemState *s = ESP32P4_PSRAM_MEM(opaque);

    if (addr == A_P4_MSPI1_CMD) {
        return 0;
    }
    if (addr < sizeof(s->mspi1_regs)) {
        return s->mspi1_regs[addr / 4];
    }
    return 0;
}

static void esp32p4_psram_mspi1_write(void *opaque, hwaddr addr,
                                      uint64_t value, unsigned int size)
{
    ESP32P4PsramMemState *s = ESP32P4_PSRAM_MEM(opaque);
    uint32_t v = (uint32_t)value;

    if (addr == A_P4_MSPI1_CMD) {
        if (v & P4_MSPI1_CMD_USR) {
            esp32p4_psram_mspi1_exec(s);
        }
        return;
    }
    if (addr < sizeof(s->mspi1_regs)) {
        s->mspi1_regs[addr / 4] = v;
    }
}

static const MemoryRegionOps esp32p4_psram_mspi1_ops = {
    .read = esp32p4_psram_mspi1_read,
    .write = esp32p4_psram_mspi1_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t esp32p4_psram_mmu_page_size(IOMMUMemoryRegion *iommu)
{
    return P4_PSRAM_MMU_MIN_PAGE_SIZE;
}

static IOMMUTLBEntry esp32p4_psram_mmu_translate(IOMMUMemoryRegion *iommu,
                                                 hwaddr addr,
                                                 IOMMUAccessFlags flag,
                                                 int iommu_idx)
{
    ESP32P4PsramMemState *s = container_of(iommu, ESP32P4PsramMemState, iommu);
    uint32_t page_size = esp32p4_psram_mem_page_size(s);
    uint32_t index = addr / page_size;
    uint32_t offset = addr % page_size;

    IOMMUTLBEntry ret = {
        .target_as = &address_space_memory,
        .iova = addr - offset,
        .translated_addr = 0,
        .addr_mask = page_size - 1,
        .perm = IOMMU_NONE,
    };

    if (index >= ESP32P4_MMU_ENTRY_COUNT) {
        return ret;
    }

    uint32_t entry = s->mmu_entries[index];
    if (!(entry & P4_PSRAM_MMU_VALID_BIT)) {
        return ret;
    }

    uint32_t page_num = entry & P4_PSRAM_MMU_PAGE_NUM_MASK;
    uint64_t phys_addr = ((uint64_t)page_num * page_size) % ESP32P4_PSRAM_SIZE;

    ret.target_as = &s->psram_as;
    ret.translated_addr = phys_addr;
    ret.perm = IOMMU_RW;
    return ret;
}

static int esp32p4_psram_mmu_attrs_to_index(IOMMUMemoryRegion *iommu,
                                            MemTxAttrs attrs)
{
    return 0;
}

static int esp32p4_psram_mmu_notify_flag_changed(IOMMUMemoryRegion *iommu,
                                                 IOMMUNotifierFlag old,
                                                 IOMMUNotifierFlag new,
                                                 Error **errp)
{
    return 0;
}

static void esp32p4_psram_mmu_class_init(ObjectClass *klass, void *data)
{
    IOMMUMemoryRegionClass *imrc = IOMMU_MEMORY_REGION_CLASS(klass);

    imrc->translate = esp32p4_psram_mmu_translate;
    imrc->attrs_to_index = esp32p4_psram_mmu_attrs_to_index;
    imrc->get_min_page_size = esp32p4_psram_mmu_page_size;
    imrc->notify_flag_changed = esp32p4_psram_mmu_notify_flag_changed;
}

static const TypeInfo esp32p4_psram_mmu_info = {
    .parent = TYPE_IOMMU_MEMORY_REGION,
    .name = TYPE_ESP32P4_PSRAM_MMU_REGION,
    .class_init = esp32p4_psram_mmu_class_init,
};

static void esp32p4_psram_mem_reset_hold(Object *obj, ResetType type)
{
    ESP32P4PsramMemState *s = ESP32P4_PSRAM_MEM(obj);

    s->mmu_item_index = 0;
    memset(s->mmu_entries, 0, sizeof(s->mmu_entries));
    s->mmu_power_ctrl = P4_PSRAM_MMU_POWER_CTRL_RESET;
    memset(s->mspi0_regs, 0, sizeof(s->mspi0_regs));
    s->mspi0_regs[A_P4_PSRAM_TIMING_CALI / 4] = P4_PSRAM_TIMING_CLK_ENA;
    memset(s->mspi1_regs, 0, sizeof(s->mspi1_regs));
    s->mspi1_regs[A_P4_MSPI1_MISC / 4] = P4_MSPI1_MISC_CS1_DIS;
    memset(s->mode_regs, 0, sizeof(s->mode_regs));
    /* AP Memory Hex-PSRAM: vendor=0x0D (AP), KGD=6 (Pass), 32 MB */
    s->mode_regs[1] = 0x0D;
    s->mode_regs[2] = (6U << 5) | 0x07U;
    s->mode_regs[3] = 0x10;
    s->mode_regs[8] = 0x03;

    esp32p4_psram_mem_invalidate_range(s, 0, ESP32P4_PSRAM_WINDOW_SIZE);
}

static void esp32p4_psram_mem_realize(DeviceState *dev, Error **errp)
{
    ESP32P4PsramMemState *s = ESP32P4_PSRAM_MEM(dev);

    esp32p4_psram_mem_reset_hold(OBJECT(dev), RESET_TYPE_COLD);

    memory_region_init_ram(&s->psram, OBJECT(dev), "esp32p4.psram",
                           ESP32P4_PSRAM_SIZE, &error_abort);
    address_space_init(&s->psram_as, &s->psram, "esp32p4.psram_as");
}

static void esp32p4_psram_mem_init(Object *obj)
{
    ESP32P4PsramMemState *s = ESP32P4_PSRAM_MEM(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32p4_psram_mem_ops, s,
                          TYPE_ESP32P4_PSRAM_MEM, ESP32P4_PSRAM_MEM_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    memory_region_init_io(&s->mspi1_iomem, obj, &esp32p4_psram_mspi1_ops, s,
                          TYPE_ESP32P4_PSRAM_MEM ".mspi1",
                          ESP32P4_PSRAM_MEM_IO_SIZE);
    sysbus_init_mmio(sbd, &s->mspi1_iomem);

    memory_region_init_iommu(&s->iommu, sizeof(s->iommu),
                             TYPE_ESP32P4_PSRAM_MMU_REGION, obj,
                             "esp32p4.psram_iommu", ESP32P4_PSRAM_WINDOW_SIZE);
    memory_region_init_alias(&s->window, obj, "esp32p4.psram_window",
                             MEMORY_REGION(&s->iommu), 0,
                             ESP32P4_PSRAM_WINDOW_SIZE);

    s->mmu_power_ctrl = P4_PSRAM_MMU_POWER_CTRL_RESET;
}

static void esp32p4_psram_mem_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = esp32p4_psram_mem_realize;
    rc->phases.hold = esp32p4_psram_mem_reset_hold;
}

static const TypeInfo esp32p4_psram_mem_info = {
    .name = TYPE_ESP32P4_PSRAM_MEM,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32P4PsramMemState),
    .instance_init = esp32p4_psram_mem_init,
    .class_init = esp32p4_psram_mem_class_init,
};

static void esp32p4_psram_mem_register_types(void)
{
    type_register_static(&esp32p4_psram_mem_info);
    type_register_static(&esp32p4_psram_mmu_info);
}

type_init(esp32p4_psram_mem_register_types)

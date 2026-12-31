/*
 * ESP32-C5 SPI_MEM (SPI0) controller
 *
 * Shared by ESP32-C5, ESP32-C61, and ESP32-H4. Owns the 512-entry MMU table
 * and translates accesses in the 32 MiB external memory window (0x42000000)
 * to either the SPI flash mirror (read-only) or the attached SSI PSRAM
 * (read-write).
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/misc/esp32c5_spi_mem.h"
#include "sysemu/block-backend.h"
#include "exec/address-spaces.h"
#include "exec/memory.h"

#define SPI_MEM_DEBUG 0

#define SPI_MEM_CMD_REG            0x000
#define SPI_MEM_FSM_REG            0x054
#define SPI_MEM_INT_CLR_REG        0x0C4
#define SPI_MEM_INT_RAW_REG        0x0C8
#define SPI_MEM_TIMING_CALI_REG    0x170
#define SPI_SMEM_AXI_ADDR_CTRL_REG 0x178
#define SPI_MEM_MMU_ITEM_CONTENT   0x37C
#define SPI_MEM_MMU_ITEM_INDEX     0x380
#define SPI_MEM_MMU_POWER_CTRL     0x384

#define SPI_MEM_MMU_FORCE_PU_BIT   (1U << 2)

static uint32_t esp32c5_spi_mem_page_size(ESP32C5SpiMemState *s)
{
    uint32_t code = (s->mmu_power_ctrl >> 3) & 3;
    switch (code) {
    case 0: return 64 * KiB;
    case 1: return 32 * KiB;
    case 2: return 16 * KiB;
    case 3: return 8 * KiB;
    default: return 64 * KiB;
    }
}

static void esp32c5_spi_mem_invalidate_range(ESP32C5SpiMemState *s,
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

static void esp32c5_spi_mem_load_page(ESP32C5SpiMemState *s,
                                      uint32_t entry_index, uint32_t mmu_val)
{
    const uint32_t page_size = esp32c5_spi_mem_page_size(s);
    const hwaddr virtual_offset = (hwaddr)entry_index * page_size;

    if (virtual_offset + page_size <= C5_EXTMEM_REGION_SIZE) {
        esp32c5_spi_mem_invalidate_range(s, virtual_offset, page_size);
    }

    if ((mmu_val & C5_MMU_VALID_BIT) && !(mmu_val & C5_MMU_ACCESS_SPIRAM) &&
        s->flash_blk) {
        const uint32_t page_number = mmu_val & C5_MMU_PAGE_NUM_MASK;
        const uint64_t physical_offset = (uint64_t)page_number * page_size;
        if (physical_offset + page_size <= s->flash_size) {
            uint8_t *flash_data =
                (uint8_t *)memory_region_get_ram_ptr(&s->flash_mr) +
                physical_offset;
#if SPI_MEM_DEBUG
            qemu_log("SPI_MEM: load flash entry=%u page=%u off=0x%" PRIx64
                     " virt=0x%" PRIx64 " page_sz=%u\n",
                     entry_index, page_number, physical_offset,
                     (uint64_t)virtual_offset, page_size);
#endif
            /* Drain in-flight m25p80 async writes before reading flash. */
            blk_drain(s->flash_blk);
            blk_pread(s->flash_blk, physical_offset, page_size, flash_data, 0);
            memory_region_flush_rom_device(&s->flash_mr, physical_offset,
                                           page_size);
        }
    }
}

static uint64_t esp32c5_spi_mem_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32C5SpiMemState *s = ESP32C5_SPI_MEM(opaque);
    uint64_t r = 0;

    switch (addr) {
    case SPI_MEM_CMD_REG:
        r = 0;
        break;
    case SPI_MEM_FSM_REG:
        r = (1 << 1);
        break;
    case SPI_MEM_INT_CLR_REG:
        r = 0;
        break;
    case SPI_MEM_TIMING_CALI_REG:
        r = (1U << 31);
        break;
    case SPI_SMEM_AXI_ADDR_CTRL_REG:
        r = 0xFC000000;
        break;
    case SPI_MEM_MMU_ITEM_CONTENT:
        if (s->mmu_item_index < C5_MMU_ENTRY_COUNT) {
            r = s->mmu_entries[s->mmu_item_index];
        }
        break;
    case SPI_MEM_MMU_ITEM_INDEX:
        r = s->mmu_item_index;
        break;
    case SPI_MEM_MMU_POWER_CTRL:
        r = s->mmu_power_ctrl;
        break;
    default:
        if (addr < ESP32C5_SPI_MEM_IO_SIZE) {
            r = s->regs[addr / sizeof(uint32_t)];
        }
        break;
    }
    return r;
}

static void esp32c5_spi_mem_write(void *opaque, hwaddr addr, uint64_t value,
                                  unsigned int size)
{
    ESP32C5SpiMemState *s = ESP32C5_SPI_MEM(opaque);
    const uint32_t wval = (uint32_t)value;

    switch (addr) {
    case SPI_MEM_INT_CLR_REG:
        s->regs[SPI_MEM_INT_RAW_REG / sizeof(uint32_t)] &= ~wval;
        break;
    case SPI_MEM_MMU_ITEM_INDEX:
        s->mmu_item_index = wval;
#if SPI_MEM_DEBUG
        qemu_log("SPI_MEM: set index=%u\n", s->mmu_item_index);
#endif
        break;
    case SPI_MEM_MMU_ITEM_CONTENT:
#if SPI_MEM_DEBUG
        qemu_log("SPI_MEM: write content entry=%u val=0x%x\n",
                 s->mmu_item_index, wval);
#endif
        if (s->mmu_item_index < C5_MMU_ENTRY_COUNT) {
            s->mmu_entries[s->mmu_item_index] = wval;
            esp32c5_spi_mem_load_page(s, s->mmu_item_index, wval);
        }
        break;
    case SPI_MEM_MMU_POWER_CTRL: {
        const uint32_t old_page_size = esp32c5_spi_mem_page_size(s);
        s->mmu_power_ctrl = wval;
#if SPI_MEM_DEBUG
        qemu_log("SPI_MEM: set power_ctrl=0x%x (page_size=%u)\n",
                 wval, esp32c5_spi_mem_page_size(s));
#endif
        if (esp32c5_spi_mem_page_size(s) != old_page_size) {
            esp32c5_spi_mem_invalidate_range(s, 0, C5_EXTMEM_REGION_SIZE);
        }
        break;
    }
    default:
        if (addr < ESP32C5_SPI_MEM_IO_SIZE) {
            s->regs[addr / sizeof(uint32_t)] = wval;
        }
        break;
    }
}

static const MemoryRegionOps esp32c5_spi_mem_ops = {
    .read  = esp32c5_spi_mem_read,
    .write = esp32c5_spi_mem_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t esp32c5_mmu_region_page_size(IOMMUMemoryRegion *iommu)
{
    return C5_MMU_MIN_PAGE_SIZE;
}

static IOMMUTLBEntry esp32c5_mmu_region_translate(IOMMUMemoryRegion *iommu,
                                                  hwaddr addr,
                                                  IOMMUAccessFlags flag,
                                                  int iommu_idx)
{
    ESP32C5SpiMemState *s = container_of(iommu, ESP32C5SpiMemState, iommu);
    const uint32_t page_size = esp32c5_spi_mem_page_size(s);
    const uint32_t index = addr / page_size;
    const uint32_t offset = addr % page_size;

    IOMMUTLBEntry ret = {
        .target_as = &address_space_memory,
        .iova = addr - offset,
        .translated_addr = 0,
        .addr_mask = page_size - 1,
        .perm = IOMMU_NONE,
    };

    if (index >= C5_MMU_ENTRY_COUNT) {
        return ret;
    }

    const uint32_t entry = s->mmu_entries[index];
    if (!(entry & C5_MMU_VALID_BIT)) {
        return ret;
    }

    const uint32_t page_num = entry & C5_MMU_PAGE_NUM_MASK;
    const uint64_t phys_addr = (uint64_t)page_num * page_size;

    if (entry & C5_MMU_ACCESS_SPIRAM) {
        if (s->psram != NULL) {
            const uint64_t psram_size = (uint64_t)s->psram->size_mbytes * MiB;
            ret.target_as = &s->psram_as;
            ret.translated_addr = phys_addr % psram_size;
            ret.perm = IOMMU_RW;
        }
    } else if (s->flash_blk != NULL && phys_addr + page_size <= s->flash_size) {
        ret.target_as = &s->flash_as;
        ret.translated_addr = phys_addr;
        ret.perm = IOMMU_RO;
    }

    return ret;
}

static int esp32c5_mmu_region_attrs_to_index(IOMMUMemoryRegion *iommu,
                                             MemTxAttrs attrs)
{
    return 0;
}

static int esp32c5_mmu_region_notify_flag_changed(IOMMUMemoryRegion *iommu,
                                                  IOMMUNotifierFlag old,
                                                  IOMMUNotifierFlag new,
                                                  Error **errp)
{
    return 0;
}

static void esp32c5_mmu_region_class_init(ObjectClass *klass, void *data)
{
    IOMMUMemoryRegionClass *imrc = IOMMU_MEMORY_REGION_CLASS(klass);

    imrc->translate = esp32c5_mmu_region_translate;
    imrc->attrs_to_index = esp32c5_mmu_region_attrs_to_index;
    imrc->get_min_page_size = esp32c5_mmu_region_page_size;
    imrc->notify_flag_changed = esp32c5_mmu_region_notify_flag_changed;
}

static const TypeInfo esp32c5_mmu_region_info = {
    .parent = TYPE_IOMMU_MEMORY_REGION,
    .name = TYPE_ESP32C5_MMU_REGION,
    .class_init = esp32c5_mmu_region_class_init,
};

static void esp32c5_spi_mem_reset_hold(Object *obj, ResetType type)
{
    ESP32C5SpiMemState *s = ESP32C5_SPI_MEM(obj);

    s->mmu_item_index = 0;
    memset(s->mmu_entries, 0, sizeof(s->mmu_entries));
    memset(s->regs, 0, sizeof(s->regs));
    s->mmu_power_ctrl = SPI_MEM_MMU_FORCE_PU_BIT;

    esp32c5_spi_mem_invalidate_range(s, 0, C5_EXTMEM_REGION_SIZE);
}

static bool esp32c5_flash_mr_accepts(void *opaque, hwaddr addr,
                                     unsigned size, bool is_write,
                                     MemTxAttrs attrs)
{
    return !is_write;
}

static const MemoryRegionOps esp32c5_flash_mr_ops = {
    .write = NULL,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.accepts = esp32c5_flash_mr_accepts,
};

static void esp32c5_spi_mem_realize(DeviceState *dev, Error **errp)
{
    ESP32C5SpiMemState *s = ESP32C5_SPI_MEM(dev);

    esp32c5_spi_mem_reset_hold(OBJECT(dev), RESET_TYPE_COLD);

    if (s->flash_blk != NULL) {
        s->flash_size = blk_getlength(s->flash_blk);
        memory_region_init_rom_device(&s->flash_mr, OBJECT(s),
                                      &esp32c5_flash_mr_ops, s,
                                      "esp32c5.spi_mem.flash_mr",
                                      s->flash_size, &error_fatal);
        address_space_init(&s->flash_as, &s->flash_mr,
                           "esp32c5.spi_mem.flash_as");
    }

    if (s->psram != NULL) {
        address_space_init(&s->psram_as, &s->psram->data_mr,
                           "esp32c5.spi_mem.psram_as");
    }
}

static void esp32c5_spi_mem_init(Object *obj)
{
    ESP32C5SpiMemState *s = ESP32C5_SPI_MEM(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32c5_spi_mem_ops, s,
                          TYPE_ESP32C5_SPI_MEM, ESP32C5_SPI_MEM_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    memory_region_init_iommu(&s->iommu, sizeof(s->iommu),
                             TYPE_ESP32C5_MMU_REGION, obj,
                             "esp32c5_iommu", C5_EXTMEM_REGION_SIZE);
    memory_region_init_alias(&s->dcache, obj, "esp32c5.dcache",
                             MEMORY_REGION(&s->iommu), 0,
                             C5_EXTMEM_REGION_SIZE);

    s->mmu_power_ctrl = SPI_MEM_MMU_FORCE_PU_BIT;
}

static void esp32c5_spi_mem_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = esp32c5_spi_mem_reset_hold;
    dc->realize = esp32c5_spi_mem_realize;
}

static const TypeInfo esp32c5_spi_mem_info = {
    .name = TYPE_ESP32C5_SPI_MEM,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32C5SpiMemState),
    .instance_init = esp32c5_spi_mem_init,
    .class_init = esp32c5_spi_mem_class_init,
};

static void esp32c5_spi_mem_register_types(void)
{
    type_register_static(&esp32c5_spi_mem_info);
    type_register_static(&esp32c5_mmu_region_info);
}

type_init(esp32c5_spi_mem_register_types)

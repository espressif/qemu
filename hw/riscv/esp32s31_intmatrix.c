/*
 * ESP32-S31 Interrupt Matrix + CLIC
 *
 * Region 0 — interrupt source-to-CPU-line mapping and INTR_STATUS registers
 *            (DR_REG_INTERRUPT_CORE0_BASE / DR_REG_INTERRUPT_CORE1_BASE)
 * Region 1 — CLIC config/ctrl registers (DR_REG_CLIC_BASE / +0x10000)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "hw/hw.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/riscv/riscv_hart.h"
#include "hw/riscv/esp32s31_intmatrix.h"
#include "esp_cpu.h"

#define BIT_SET(reg, bit)       ((reg) & BIT_ULL(bit))
#define LEVELS_SET(a, b)        ((a)[(b) / 64] &  (1ULL << ((b) % 64)))
#define LEVELS_RAISE(a, b)      do { (a)[(b) / 64] |=  (1ULL << ((b) % 64)); } while (0)
#define LEVELS_LOWER(a, b)      do { (a)[(b) / 64] &= ~(1ULL << ((b) % 64)); } while (0)

/* Region 0 offsets from IDF interrupt_core0_reg.h */
#define INTMTX_STATUS0_OFF      0x2A8
#define INTMTX_STATUS_WORDS     6
#define INTMTX_DATE_OFF         0x7FC
#define INTMTX_DATE_VALUE       38834448

/* Region 1 CLIC offsets from IDF clic_reg.h */
#define CLIC_CONFIG_OFF         0x000
#define CLIC_INFO_OFF           0x004
#define CLIC_THRESH_OFF         0x008
#define CLIC_CTRL_OFF           0x1000

/* Read from ESP32-S31 v0.0 silicon: num_int=48, ctlbits=3 */
#define S31_CLIC_INFO_VALUE     0x08600030
#define CLIC_CTL_PAD_MASK       0x1Fu
#define CLIC_ATTR_MODE_MASK     0xC0u
#define CLIC_ATTR_MODE_M        0xC0u
#define CLIC_ATTR_WRITABLE_MASK 0x07u
#define CLIC_ATTR_TRIG_SHIFT    1
#define CLIC_ATTR_TRIG_MASK     0x03u
#define CLIC_TRIG_EDGE_POS      0x01u
#define CLIC_TRIG_EDGE_NEG      0x03u
#define CLIC_CTRL_RESET_VALUE   ((CLIC_CTL_PAD_MASK << 24) | \
                                 (CLIC_ATTR_MODE_M << 16))

static uint8_t sanitize_attr(const ESP32S31IntMatrixState *s, uint8_t attr)
{
    uint8_t mode = extract32(s->clic_config, 4, 2) ? (attr & CLIC_ATTR_MODE_MASK)
                                                   : CLIC_ATTR_MODE_M;
    return mode | (attr & CLIC_ATTR_WRITABLE_MASK);
}

static bool line_is_smode(const ESP32S31IntMatrixState *s, int line)
{
    uint32_t nmbits = extract32(s->clic_config, 4, 2);
    if (nmbits == 0 || line <= 0 || line >= ESP32S31_CLIC_NUM_INT) {
        return false;
    }
    uint8_t attr = (s->clic_ctrl[line] >> 16) & 0xFF;
    return (attr >> 6) == 1;
}

static uint8_t line_trig(const ESP32S31IntMatrixState *s, int line)
{
    if (line <= 0 || line >= ESP32S31_CLIC_NUM_INT) {
        return 0;
    }
    uint8_t attr = (s->clic_ctrl[line] >> 16) & 0xFFu;
    return (attr >> CLIC_ATTR_TRIG_SHIFT) & CLIC_ATTR_TRIG_MASK;
}

static bool line_is_edge(const ESP32S31IntMatrixState *s, int line)
{
    return (line_trig(s, line) & 1u) != 0;
}

static int get_output_line_level(ESP32S31IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32S31_CPU_INT_COUNT) {
        return 0;
    }
    for (int i = 0; i < ESP32S31_INT_MATRIX_INPUTS; i++) {
        if (s->irq_map[i] == line && LEVELS_SET(s->irq_levels, i)) {
            return 1;
        }
    }
    return 0;
}

static void maybe_latch_edge(ESP32S31IntMatrixState *s, int line,
                             int old_level, int new_level)
{
    if (line <= 0 || line > ESP32S31_CPU_INT_COUNT || old_level == new_level) {
        return;
    }
    const uint8_t trig = line_trig(s, line);
    if ((trig == CLIC_TRIG_EDGE_POS && !old_level && new_level) ||
        (trig == CLIC_TRIG_EDGE_NEG && old_level && !new_level)) {
        s->irq_edge_pending |= BIT_ULL(line);
    }
}

static bool line_is_pending(ESP32S31IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32S31_CPU_INT_COUNT) {
        return false;
    }
    if (line_is_edge(s, line)) {
        return BIT_SET(s->irq_edge_pending, line) != 0;
    }
    return get_output_line_level(s, line) != 0;
}

static bool line_should_assert(ESP32S31IntMatrixState *s, int line)
{
    if (line == 0 || line > ESP32S31_CPU_INT_COUNT) {
        return false;
    }
    uint8_t thres = line_is_smode(s, line) ? s->s_irq_thres : s->irq_thres;
    uint8_t level = s->irq_prio[line] | 0x1F;
    return BIT_SET(s->irq_enabled, line) &&
           line_is_pending(s, line) &&
           (level > thres);
}

static void update_line(ESP32S31IntMatrixState *s, int line)
{
    if (line == 0 || line > ESP32S31_CPU_INT_COUNT) {
        return;
    }
    if (line_should_assert(s, line)) {
        qemu_irq_raise(s->out_irqs[line]);
    } else {
        qemu_irq_lower(s->out_irqs[line]);
    }
}

static void refresh_all(ESP32S31IntMatrixState *s)
{
    for (uint32_t i = 1; i <= ESP32S31_CPU_INT_COUNT; i++) {
        update_line(s, i);
    }
}

static void clic_shv_ack(void *opaque, uint32_t line)
{
    ESP32S31IntMatrixState *s = ESP32S31_INTMATRIX(opaque);
    if (line > 0 && line <= ESP32S31_CPU_INT_COUNT && line_is_edge(s, line)) {
        s->irq_edge_pending &= ~BIT_ULL(line);
        update_line(s, line);
    }
}

static void irq_handler(void *opaque, int n, int level)
{
    ESP32S31IntMatrixState *s = ESP32S31_INTMATRIX(opaque);
    assert(n < ESP32S31_INT_MATRIX_INPUTS);

    level = level ? 1 : 0;
    const int former_level = LEVELS_SET(s->irq_levels, n) ? 1 : 0;
    if (former_level == level) {
        return;
    }

    const int line = s->irq_map[n];
    const int old_out = get_output_line_level(s, line);
    if (level) {
        LEVELS_RAISE(s->irq_levels, n);
    } else {
        LEVELS_LOWER(s->irq_levels, n);
    }
    const int new_out = get_output_line_level(s, line);

    maybe_latch_edge(s, line, old_out, new_out);
    update_line(s, line);
}

/* Region 0 — Interrupt mapping & status registers */

static uint64_t map_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32S31IntMatrixState *s = ESP32S31_INTMATRIX(opaque);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (idx < ESP32S31_INT_MATRIX_INPUTS) {
        return s->irq_map_raw[idx];
    }
    if (addr >= INTMTX_STATUS0_OFF &&
        addr < INTMTX_STATUS0_OFF + INTMTX_STATUS_WORDS * sizeof(uint32_t)) {
        const uint32_t word = (addr - INTMTX_STATUS0_OFF) / sizeof(uint32_t);
        const uint64_t pair = s->irq_levels[word / 2];
        return (word & 1) ? (uint32_t)(pair >> 32) : (uint32_t)pair;
    }
    if (addr == INTMTX_DATE_OFF) {
        return INTMTX_DATE_VALUE;
    }
    return 0;
}

static void map_write(void *opaque, hwaddr addr, uint64_t value,
                      unsigned int size)
{
    ESP32S31IntMatrixState *s = ESP32S31_INTMATRIX(opaque);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (idx < ESP32S31_INT_MATRIX_INPUTS) {
        const uint8_t old_line = s->irq_map[idx];
        const uint8_t new_line = value & 0x3f;
        s->irq_map_raw[idx] = value & 0x3ff;
        if (old_line != new_line) {
            const int old_prev = get_output_line_level(s, old_line);
            const int new_prev = get_output_line_level(s, new_line);
            s->irq_map[idx] = new_line;
            const int old_now = get_output_line_level(s, old_line);
            const int new_now = get_output_line_level(s, new_line);
            maybe_latch_edge(s, old_line, old_prev, old_now);
            maybe_latch_edge(s, new_line, new_prev, new_now);
            update_line(s, old_line);
            update_line(s, new_line);
        }
    }
}

static const MemoryRegionOps map_ops = {
    .read = map_read,
    .write = map_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* Region 1 — CLIC registers */

static uint64_t clic_read_common(ESP32S31IntMatrixState *s, hwaddr addr,
                                 unsigned int size, bool smode)
{
    if (addr == CLIC_CONFIG_OFF) {
        if (smode) {
            return extract32(s->clic_config, 4, 2) >= 1
                   ? (s->clic_config & 0x1Fu) : 0;
        }
        return s->clic_config;
    } else if (addr == CLIC_INFO_OFF) {
        return S31_CLIC_INFO_VALUE;
    } else if (addr == CLIC_THRESH_OFF) {
        if (smode) {
            return (uint32_t)s->s_irq_thres | ((uint32_t)s->s_irq_thres << 24);
        }
        return (uint32_t)s->irq_thres << 24;
    } else if (addr >= CLIC_CTRL_OFF &&
               addr < CLIC_CTRL_OFF + ESP32S31_CLIC_NUM_INT * 4) {
        uint32_t line = (addr - CLIC_CTRL_OFF) / 4;
        if (line < ESP32S31_CLIC_NUM_INT) {
            if (smode && !line_is_smode(s, line)) {
                return 0;
            }
            uint8_t ip = line_is_pending(s, line) ? 1u : 0u;
            uint8_t ie = (line <= ESP32S31_CPU_INT_COUNT &&
                          BIT_SET(s->irq_enabled, line)) ? 1u : 0u;
            uint8_t attr = sanitize_attr(s, (s->clic_ctrl[line] >> 16) & 0xFFu);
            uint8_t ctl = ((line <= ESP32S31_CPU_INT_COUNT)
                           ? s->irq_prio[line]
                           : ((s->clic_ctrl[line] >> 24) & 0xFFu)) |
                          CLIC_CTL_PAD_MASK;
            uint32_t val = (uint32_t)ip |
                           ((uint32_t)ie << 8) |
                           ((uint32_t)attr << 16) |
                           ((uint32_t)ctl << 24);
            return val >> ((addr & 3) * 8);
        }
    }
    return 0;
}

static void clic_write_common(ESP32S31IntMatrixState *s, hwaddr addr,
                              uint64_t value, unsigned int size, bool smode)
{
    if (addr == CLIC_CONFIG_OFF) {
        if (!smode) {
            /* NVBITS (bit 0) is RO=1 */
            s->clic_config = (value & ~1u) | 1u;
            if (s->cpu) {
                esp_cpu_clic_set_cfg(s->cpu, s->clic_config);
            }
            refresh_all(s);
        }
    } else if (addr == CLIC_THRESH_OFF) {
        if (smode) {
            uint8_t prio = (value & 0xFF000000u) ? ((value >> 24) & 0xff)
                                                 : (value & 0xff);
            if (prio != s->s_irq_thres) {
                s->s_irq_thres = prio;
                refresh_all(s);
            }
        } else {
            const uint8_t prio = (value >> 24) & 0xff;
            if (prio != s->irq_thres) {
                s->irq_thres = prio;
                refresh_all(s);
            }
        }
    } else if (addr >= CLIC_CTRL_OFF &&
               addr < CLIC_CTRL_OFF + ESP32S31_CLIC_NUM_INT * 4) {
        const uint32_t base = addr & ~3u;
        const uint32_t line = (base - CLIC_CTRL_OFF) / 4;
        if (line < ESP32S31_CLIC_NUM_INT && line <= ESP32S31_CPU_INT_COUNT) {
            if (smode && !line_is_smode(s, line)) {
                return;
            }
            const bool was_edge = line_is_edge(s, line);
            const int old_level = get_output_line_level(s, line);
            uint32_t old = s->clic_ctrl[line];
            uint32_t cur = old;
            const uint32_t byte_off = addr & 3;
            bool ip_written = false;
            for (unsigned i = 0; i < size; i++) {
                const uint32_t b = byte_off + i;
                const uint32_t shift = b * 8;
                uint8_t byte_val = (uint8_t)((value >> (i * 8)) & 0xFFu);
                if (b == 0) {
                    ip_written = true;
                    byte_val &= 1u;
                } else if (b == 1) {
                    byte_val &= 1u;
                } else if (b == 2) {
                    if (smode) {
                        /* S-mode cannot change attr.mode bits [7:6] */
                        byte_val = (byte_val & CLIC_ATTR_WRITABLE_MASK) |
                                   ((old >> 16) & CLIC_ATTR_MODE_MASK);
                    } else {
                        byte_val = sanitize_attr(s, byte_val);
                    }
                } else if (b == 3) {
                    byte_val |= CLIC_CTL_PAD_MASK;
                }
                cur &= ~(0xFFu << shift);
                cur |= ((uint32_t)byte_val) << shift;
            }
            s->clic_ctrl[line] = cur;

            const bool now_edge = line_is_edge(s, line);
            if (!was_edge && now_edge) {
                if (old_level) {
                    s->irq_edge_pending |= BIT_ULL(line);
                } else {
                    s->irq_edge_pending &= ~BIT_ULL(line);
                }
            } else if (was_edge && !now_edge) {
                s->irq_edge_pending &= ~BIT_ULL(line);
            } else if (was_edge && ip_written) {
                if (cur & 1u) {
                    s->irq_edge_pending |= BIT_ULL(line);
                } else {
                    s->irq_edge_pending &= ~BIT_ULL(line);
                }
            }

            const uint8_t ie = (cur >> 8) & 1;
            if (ie) {
                s->irq_enabled |= BIT_ULL(line);
            } else {
                s->irq_enabled &= ~BIT_ULL(line);
            }
            s->irq_prio[line] = ((cur >> 24) & 0xFFu) | CLIC_CTL_PAD_MASK;
            if (s->cpu) {
                esp_cpu_clic_set_line(s->cpu, line, (cur >> 16) & 0xFFu,
                                      s->irq_prio[line]);
            }

            update_line(s, line);
        }
    }
}

static uint64_t clic_read(void *opaque, hwaddr addr, unsigned int size)
{
    return clic_read_common(ESP32S31_INTMATRIX(opaque), addr, size, false);
}

static void clic_write(void *opaque, hwaddr addr, uint64_t value,
                       unsigned int size)
{
    clic_write_common(ESP32S31_INTMATRIX(opaque), addr, value, size, false);
}

static uint64_t sclic_read(void *opaque, hwaddr addr, unsigned int size)
{
    return clic_read_common(ESP32S31_INTMATRIX(opaque), addr, size, true);
}

static void sclic_write(void *opaque, hwaddr addr, uint64_t value,
                        unsigned int size)
{
    clic_write_common(ESP32S31_INTMATRIX(opaque), addr, value, size, true);
}

static const MemoryRegionOps clic_ops = {
    .read = clic_read,
    .write = clic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static const MemoryRegionOps sclic_ops = {
    .read = sclic_read,
    .write = sclic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static void esp32s31_intmatrix_reset_hold(Object *obj, ResetType type)
{
    ESP32S31IntMatrixState *s = ESP32S31_INTMATRIX(obj);

    memset(s->irq_map, 0, sizeof(s->irq_map));
    memset(s->irq_map_raw, 0, sizeof(s->irq_map_raw));
    for (int i = 0; i <= ESP32S31_CPU_INT_COUNT; i++) {
        s->irq_prio[i] = CLIC_CTL_PAD_MASK;
    }
    for (int i = 0; i < ESP32S31_CLIC_NUM_INT; i++) {
        s->clic_ctrl[i] = CLIC_CTRL_RESET_VALUE;
    }
    memset(s->irq_levels, 0, sizeof(s->irq_levels));
    s->clic_config = 1; /* NVBITS=1 */
    s->irq_thres = 0;
    s->s_irq_thres = 0;
    s->irq_enabled = 0;
    s->irq_edge_pending = 0;
    for (int i = 0; i <= ESP32S31_CPU_INT_COUNT; i++) {
        qemu_irq_lower(s->out_irqs[i]);
    }

    if (s->cpu) {
        esp_cpu_clic_set_cfg(s->cpu, s->clic_config);
        riscv_csr_write(&s->cpu->parent_obj.env, CSR_MIE, 0xFFFFFFFFu);
    }
}

static void esp32s31_intmatrix_realize(DeviceState *dev, Error **errp)
{
    ESP32S31IntMatrixState *s = ESP32S31_INTMATRIX(dev);
    if (s->cpu) {
        esp_cpu_set_clic_shv_ack_cb(s->cpu, clic_shv_ack, s);
    }
    esp32s31_intmatrix_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}

static void esp32s31_intmatrix_init(Object *obj)
{
    ESP32S31IntMatrixState *s = ESP32S31_INTMATRIX(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->map_iomem, obj, &map_ops, s,
                          TYPE_ESP32S31_INTMATRIX ".map",
                          ESP32S31_INT_MATRIX_MAP_IO_SIZE);
    sysbus_init_mmio(sbd, &s->map_iomem);

    memory_region_init_io(&s->clic_iomem, obj, &clic_ops, s,
                          TYPE_ESP32S31_INTMATRIX ".clic",
                          ESP32S31_CLIC_IO_SIZE);
    sysbus_init_mmio(sbd, &s->clic_iomem);

    memory_region_init_io(&s->sclic_iomem, obj, &sclic_ops, s,
                          TYPE_ESP32S31_INTMATRIX ".sclic",
                          ESP32S31_CLIC_IO_SIZE);
    sysbus_init_mmio(sbd, &s->sclic_iomem);

    qdev_init_gpio_in(DEVICE(s), irq_handler, ESP32S31_INT_MATRIX_INPUTS);
    qdev_init_gpio_out_named(DEVICE(s), s->out_irqs,
                             ESP32S31_INT_MATRIX_OUTPUT_NAME,
                             ESP32S31_CPU_INT_COUNT + 1);
}

static Property esp32s31_intmatrix_props[] = {
    DEFINE_PROP_LINK("cpu", ESP32S31IntMatrixState, cpu,
                     TYPE_ESP_RISCV_CPU, EspRISCVCPU *),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp32s31_intmatrix_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = esp32s31_intmatrix_reset_hold;
    dc->realize = esp32s31_intmatrix_realize;
    device_class_set_props(dc, esp32s31_intmatrix_props);
}

static const TypeInfo esp32s31_intmatrix_info = {
    .name          = TYPE_ESP32S31_INTMATRIX,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S31IntMatrixState),
    .instance_init = esp32s31_intmatrix_init,
    .class_init    = esp32s31_intmatrix_class_init,
};

static void esp32s31_intmatrix_register_types(void)
{
    type_register_static(&esp32s31_intmatrix_info);
}

type_init(esp32s31_intmatrix_register_types)

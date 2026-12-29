/*
 * ESP32-P4 Interrupt Matrix + CLIC
 *
 * Region 0 — interrupt source-to-CPU-line mapping (DR_REG_INTMTX_BASE)
 * Region 1 — CLIC config/ctrl registers (DR_REG_CLIC_BASE)
 *
 * Forked from esp32c61_intmatrix.c with P4-specific interrupt count (136).
 * Phase 1: single HP core0. Dual-core (core1 map @ +0x800, CLIC @ +0x10000)
 * is deferred.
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
#include "hw/riscv/esp32p4_intmatrix.h"
#include "esp_cpu.h"

#define BIT_SET(reg, bit)       ((reg) & BIT_ULL(bit))

#define LEVELS_SET(a, b)        ((a)[(b) / 64] &  (1ULL << ((b) % 64)))
#define LEVELS_RAISE(a, b)      do { (a)[(b) / 64] |=  (1ULL << ((b) % 64)); } while (0)
#define LEVELS_LOWER(a, b)      do { (a)[(b) / 64] &= ~(1ULL << ((b) % 64)); } while (0)

#define CLIC_CONFIG_OFF         0x000
#define CLIC_INFO_OFF           0x004
#define CLIC_THRESH_OFF         0x008
#define CLIC_CTRL_OFF           0x1000

/* Verified on ESP32-P4 v3.1 silicon: num_trigger=4, ctlbits=3, num_int=48. */
#define P4_CLIC_INFO_VALUE      0x08600030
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

static uint8_t sanitize_attr(const ESP32P4IntMatrixState *s, uint8_t attr)
{
    uint8_t mode = extract32(s->clic_config, 4, 2) ? (attr & CLIC_ATTR_MODE_MASK)
                                                   : CLIC_ATTR_MODE_M;
    return mode | (attr & CLIC_ATTR_WRITABLE_MASK);
}

static uint8_t line_trig(const ESP32P4IntMatrixState *s, int line)
{
    if (line <= 0 || line >= ESP32P4_CLIC_NUM_INT) {
        return 0;
    }
    uint8_t attr = (s->clic_ctrl[line] >> 16) & 0xFFu;
    return (attr >> CLIC_ATTR_TRIG_SHIFT) & CLIC_ATTR_TRIG_MASK;
}

static bool line_is_edge(const ESP32P4IntMatrixState *s, int line)
{
    return (line_trig(s, line) & 1u) != 0;
}

static int get_output_line_level(ESP32P4IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32P4_CPU_INT_COUNT) {
        return 0;
    }
    for (int i = 0; i < ESP32P4_INT_MATRIX_INPUTS; i++) {
        if (s->irq_map[i] == line && LEVELS_SET(s->irq_levels, i)) {
            return 1;
        }
    }
    return 0;
}

static void maybe_latch_edge(ESP32P4IntMatrixState *s, int line,
                             int old_level, int new_level)
{
    if (line <= 0 || line > ESP32P4_CPU_INT_COUNT || old_level == new_level) {
        return;
    }
    const uint8_t trig = line_trig(s, line);
    if ((trig == CLIC_TRIG_EDGE_POS && !old_level && new_level) ||
        (trig == CLIC_TRIG_EDGE_NEG && old_level && !new_level)) {
        s->irq_edge_pending |= BIT_ULL(line);
    }
}

static bool line_is_pending(ESP32P4IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32P4_CPU_INT_COUNT) {
        return false;
    }
    if (line_is_edge(s, line)) {
        return BIT_SET(s->irq_edge_pending, line) != 0;
    }
    return get_output_line_level(s, line) != 0;
}

static bool line_should_assert(ESP32P4IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32P4_CPU_INT_COUNT) {
        return false;
    }
    uint8_t level = s->irq_prio[line] | CLIC_CTL_PAD_MASK;
    return BIT_SET(s->irq_enabled, line) &&
           line_is_pending(s, line) &&
           (level > s->irq_thres);
}

static void update_line(ESP32P4IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32P4_CPU_INT_COUNT) {
        return;
    }
    if (line_should_assert(s, line)) {
        qemu_irq_raise(s->out_irqs[line]);
    } else {
        qemu_irq_lower(s->out_irqs[line]);
    }
}

static void refresh_all(ESP32P4IntMatrixState *s)
{
    for (uint32_t i = 1; i <= ESP32P4_CPU_INT_COUNT; i++) {
        update_line(s, i);
    }
}

static void clic_shv_ack(void *opaque, uint32_t line)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(opaque);
    if (line > 0 && line <= ESP32P4_CPU_INT_COUNT && line_is_edge(s, line)) {
        s->irq_edge_pending &= ~BIT_ULL(line);
        update_line(s, line);
    }
}

static void irq_handler(void *opaque, int n, int level)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(opaque);
    assert(n < ESP32P4_INT_MATRIX_INPUTS);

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

/* Region 0 — Interrupt mapping and status registers */

/*
 * Sources 0..127 map at 0x000..0x1fc, followed by INTR_STATUS_REG_0..3 at
 * 0x200..0x20c and CLOCK_GATE at 0x210. Rev >= 3.0 appends three map registers
 * at 0x214..0x21c (IDF source IDs 133..135) and INTR_STATUS_REG_4 at 0x220.
 */
#define MAP_LO_END          128
#define MAP_STATUS_START    (0x200 / sizeof(uint32_t))
#define MAP_STATUS_END      (0x210 / sizeof(uint32_t))
#define MAP_HI_START        (0x214 / sizeof(uint32_t))
#define MAP_STATUS4_REG     (0x220 / sizeof(uint32_t))

static bool is_map_index(uint32_t idx)
{
    return idx < MAP_LO_END ||
           (idx >= MAP_HI_START && idx < ESP32P4_INT_MATRIX_INPUTS);
}

static uint64_t map_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(opaque);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (is_map_index(idx)) {
        return s->irq_map[idx];
    } else if (idx >= MAP_STATUS_START && idx < MAP_STATUS_END) {
        /* Raw source levels (0..127), regardless of mapping. Read-only. */
        const uint32_t word = idx - MAP_STATUS_START;
        return (uint32_t)(s->irq_levels[word / 2] >> ((word % 2) * 32));
    } else if (idx == MAP_STATUS4_REG) {
        /* Raw source levels for rev >= 3.0 sources 133..135 in bits [2:0]. */
        const unsigned shift = MAP_HI_START - MAP_LO_END;
        return (uint32_t)((s->irq_levels[2] >> shift) & 0x7u);
    }
    return 0;
}

static void map_write(void *opaque, hwaddr addr, uint64_t value,
                      unsigned int size)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(opaque);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (is_map_index(idx)) {
        const uint8_t old_line = s->irq_map[idx];
        const uint8_t new_line = value & 0x3f;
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
    .read  = map_read,
    .write = map_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* Region 1 — CLIC registers */

static uint64_t clic_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(opaque);

    if (addr == CLIC_CONFIG_OFF) {
        return s->clic_config;
    } else if (addr == CLIC_INFO_OFF) {
        return P4_CLIC_INFO_VALUE;
    } else if (addr == CLIC_THRESH_OFF) {
        return (uint32_t)s->irq_thres << 24;
    } else if (addr >= CLIC_CTRL_OFF &&
               addr < CLIC_CTRL_OFF + ESP32P4_CLIC_NUM_INT * 4) {
        uint32_t line = (addr - CLIC_CTRL_OFF) / 4;
        if (line < ESP32P4_CLIC_NUM_INT) {
            uint8_t ip = line_is_pending(s, line) ? 1u : 0u;
            uint8_t ie = (line <= ESP32P4_CPU_INT_COUNT &&
                          BIT_SET(s->irq_enabled, line)) ? 1u : 0u;
            uint8_t attr = sanitize_attr(s, (s->clic_ctrl[line] >> 16) & 0xFFu);
            uint8_t ctl = ((line <= ESP32P4_CPU_INT_COUNT)
                           ? s->irq_prio[line]
                           : ((s->clic_ctrl[line] >> 24) & 0xFFu)) |
                          CLIC_CTL_PAD_MASK;
            uint32_t val = (uint32_t)ip |
                           ((uint32_t)ie << 8) |
                           ((uint32_t)attr << 16) |
                           ((uint32_t)ctl << 24);
            /* The model only sees the addressed bytes, not an aligned word */
            return val >> ((addr & 3) * 8);
        }
    }
    return 0;
}

static void clic_write(void *opaque, hwaddr addr, uint64_t value,
                       unsigned int size)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(opaque);

    if (addr == CLIC_CONFIG_OFF) {
        s->clic_config = value;
    } else if (addr == CLIC_THRESH_OFF) {
        const uint8_t prio = (value >> 24) & 0xff;
        if (prio != s->irq_thres) {
            s->irq_thres = prio;
            refresh_all(s);
        }
    } else if (addr >= CLIC_CTRL_OFF &&
               addr < CLIC_CTRL_OFF + ESP32P4_CLIC_NUM_INT * 4) {
        const uint32_t base = addr & ~3u;
        const uint32_t line = (base - CLIC_CTRL_OFF) / 4;
        if (line < ESP32P4_CLIC_NUM_INT && line <= ESP32P4_CPU_INT_COUNT) {
            const bool was_edge = line_is_edge(s, line);
            const int old_level = get_output_line_level(s, line);
            uint32_t cur = s->clic_ctrl[line];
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
                    byte_val = sanitize_attr(s, byte_val);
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

            if ((cur >> 8) & 1u) {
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

static const MemoryRegionOps clic_ops = {
    .read  = clic_read,
    .write = clic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static void esp32p4_intmatrix_reset_hold(Object *obj, ResetType type)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(obj);

    memset(s->irq_map, 0, sizeof(s->irq_map));
    for (int i = 0; i <= ESP32P4_CPU_INT_COUNT; i++) {
        s->irq_prio[i] = CLIC_CTL_PAD_MASK;
    }
    for (int i = 0; i < ESP32P4_CLIC_NUM_INT; i++) {
        s->clic_ctrl[i] = CLIC_CTRL_RESET_VALUE;
    }
    memset(s->irq_levels, 0, sizeof(s->irq_levels));
    s->clic_config = 0;
    s->irq_thres = 0;
    s->irq_enabled = 0;
    s->irq_edge_pending = 0;
    for (int i = 0; i <= ESP32P4_CPU_INT_COUNT; i++) {
        qemu_irq_lower(s->out_irqs[i]);
    }

    if (s->cpu) {
        riscv_csr_write(&s->cpu->parent_obj.env, CSR_MIE, 0xFFFFFFFFu);
    }
}

static void esp32p4_intmatrix_realize(DeviceState *dev, Error **errp)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(dev);
    if (s->cpu) {
        esp_cpu_set_clic_shv_ack_cb(s->cpu, clic_shv_ack, s);
    }
    esp32p4_intmatrix_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}

static void esp32p4_intmatrix_init(Object *obj)
{
    ESP32P4IntMatrixState *s = ESP32P4_INTMATRIX(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->map_iomem, obj, &map_ops, s,
                          TYPE_ESP32P4_INTMATRIX ".map",
                          ESP32P4_INT_MATRIX_MAP_IO_SIZE);
    sysbus_init_mmio(sbd, &s->map_iomem);

    memory_region_init_io(&s->clic_iomem, obj, &clic_ops, s,
                          TYPE_ESP32P4_INTMATRIX ".clic",
                          ESP32P4_CLIC_IO_SIZE);
    sysbus_init_mmio(sbd, &s->clic_iomem);

    qdev_init_gpio_in(DEVICE(s), irq_handler, ESP32P4_INT_MATRIX_INPUTS);
    qdev_init_gpio_out_named(DEVICE(s), s->out_irqs,
                             ESP32P4_INT_MATRIX_OUTPUT_NAME,
                             ESP32P4_CPU_INT_COUNT + 1);
}

static Property esp32p4_intmatrix_props[] = {
    DEFINE_PROP_LINK("cpu", ESP32P4IntMatrixState, cpu,
                     TYPE_ESP_RISCV_CPU, EspRISCVCPU *),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp32p4_intmatrix_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = esp32p4_intmatrix_reset_hold;
    dc->realize = esp32p4_intmatrix_realize;
    device_class_set_props(dc, esp32p4_intmatrix_props);
}

static const TypeInfo esp32p4_intmatrix_info = {
    .name          = TYPE_ESP32P4_INTMATRIX,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32P4IntMatrixState),
    .instance_init = esp32p4_intmatrix_init,
    .class_init    = esp32p4_intmatrix_class_init,
};

static void esp32p4_intmatrix_register_types(void)
{
    type_register_static(&esp32p4_intmatrix_info);
}

type_init(esp32p4_intmatrix_register_types)

/*
 * Shared ESP RISC-V Interrupt Matrix + CLIC base class
 *
 * Region 0 — interrupt source-to-CPU-line mapping and INTR_STATUS registers
 * Region 1 — machine-mode CLIC config/ctrl registers
 * Region 2 — optional supervisor-mode CLIC alias registers (when has_smode)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/riscv/esp_clic.h"

#define BIT_SET(reg, bit)       ((reg) & BIT_ULL(bit))

#define LEVELS_SET(a, b)        ((a)[(b) / 64] &  (1ULL << ((b) % 64)))
#define LEVELS_RAISE(a, b)      do { \
        (a)[(b) / 64] |= (1ULL << ((b) % 64)); \
    } while (0)
#define LEVELS_LOWER(a, b)      do { \
        (a)[(b) / 64] &= ~(1ULL << ((b) % 64)); \
    } while (0)

#define CLIC_CONFIG_OFF         0x000
#define CLIC_INFO_OFF           0x004
#define CLIC_CTRL_OFF           0x1000

#define CLIC_CFG_MNLBITS_SHIFT  0
#define CLIC_CFG_NMBITS_SHIFT   4
#define CLIC_CFG_SNLBITS_SHIFT  16
#define CLIC_CFG_UNLBITS_SHIFT  24
#define CLIC_CFG_NLBITS_MAX     8u
#define CLIC_CFG_SCLIC_MASK     ((0xFu << CLIC_CFG_UNLBITS_SHIFT) | \
                                 (0xFu << CLIC_CFG_SNLBITS_SHIFT))

#define CLIC_MAP_LINE_MASK      0x3Fu
#define CLIC_CTL_PAD_MASK       0x1Fu
#define CLIC_ATTR_MODE_MASK     0xC0u
#define CLIC_ATTR_MODE_U        0x00u
#define CLIC_ATTR_MODE_S        0x40u
#define CLIC_ATTR_MODE_M        0xC0u
#define CLIC_ATTR_WRITABLE_MASK 0x07u
#define CLIC_ATTR_TRIG_SHIFT    1
#define CLIC_ATTR_TRIG_MASK     0x03u
#define CLIC_TRIG_EDGE_POS      0x01u
#define CLIC_TRIG_EDGE_NEG      0x03u
#define CLIC_CTRL_RESET_VALUE   ((CLIC_CTL_PAD_MASK << 24) | \
                                 (CLIC_ATTR_MODE_M << 16))

/* ------------------------------------------------------------------ */
/*  Core interrupt logic                                               */
/* ------------------------------------------------------------------ */

static inline uint8_t source_line(const ESPClicState *s, uint32_t src)
{
    return s->irq_map[src] & CLIC_MAP_LINE_MASK;
}

static uint32_t sanitize_clic_config(const ESPClicState *s, uint32_t val)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    const uint32_t nmbits_max = cls->has_smode ? 2u : 1u;
    const uint32_t mnlbits = MIN(extract32(val, CLIC_CFG_MNLBITS_SHIFT, 4),
                                 CLIC_CFG_NLBITS_MAX);
    const uint32_t nmbits = MIN(extract32(val, CLIC_CFG_NMBITS_SHIFT, 2),
                                nmbits_max);
    const uint32_t snlbits = MIN(extract32(val, CLIC_CFG_SNLBITS_SHIFT, 4),
                                 CLIC_CFG_NLBITS_MAX);
    const uint32_t unlbits = MIN(extract32(val, CLIC_CFG_UNLBITS_SHIFT, 4),
                                 CLIC_CFG_NLBITS_MAX);

    return (unlbits << CLIC_CFG_UNLBITS_SHIFT) |
           (snlbits << CLIC_CFG_SNLBITS_SHIFT) |
           (nmbits << CLIC_CFG_NMBITS_SHIFT) |
           (mnlbits << CLIC_CFG_MNLBITS_SHIFT);
}

static uint8_t effective_attr_mode(const ESPClicState *s, uint8_t raw_attr)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    const uint32_t nmbits = extract32(s->clic_config,
                                      CLIC_CFG_NMBITS_SHIFT, 2);

    if (nmbits == 0) {
        return CLIC_ATTR_MODE_M;
    }
    if (nmbits == 1) {
        if (raw_attr & 0x80u) {
            return CLIC_ATTR_MODE_M;
        }
        return cls->has_smode ? CLIC_ATTR_MODE_S : CLIC_ATTR_MODE_U;
    }
    return raw_attr & CLIC_ATTR_MODE_MASK;
}

static uint8_t sanitize_attr(const ESPClicState *s, uint8_t attr)
{
    return effective_attr_mode(s, attr) | (attr & CLIC_ATTR_WRITABLE_MASK);
}

static bool line_is_smode(const ESPClicState *s, int line)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    if (!cls->has_smode || line <= 0 || line >= ESP_CLIC_NUM_INT) {
        return false;
    }
    uint8_t raw_attr = (s->clic_ctrl[line] >> 16) & 0xFFu;
    return effective_attr_mode(s, raw_attr) == CLIC_ATTR_MODE_S;
}

static uint8_t line_trig(const ESPClicState *s, int line)
{
    if (line <= 0 || line >= ESP_CLIC_NUM_INT) {
        return 0;
    }
    uint8_t attr = (s->clic_ctrl[line] >> 16) & 0xFFu;
    return (attr >> CLIC_ATTR_TRIG_SHIFT) & CLIC_ATTR_TRIG_MASK;
}

static bool line_is_edge(const ESPClicState *s, int line)
{
    return (line_trig(s, line) & 1u) != 0;
}

static int get_output_line_level(const ESPClicState *s, int line)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    if (line <= 0 || line > ESP_CLIC_CPU_INT_COUNT) {
        return 0;
    }
    for (uint32_t i = 0; i < cls->num_inputs; i++) {
        if (source_line(s, i) == line && LEVELS_SET(s->irq_levels, i)) {
            return 1;
        }
    }
    return 0;
}

static void maybe_latch_edge(ESPClicState *s, int line,
                             int old_level, int new_level)
{
    if (line <= 0 || line > ESP_CLIC_CPU_INT_COUNT || old_level == new_level) {
        return;
    }
    const uint8_t trig = line_trig(s, line);
    if ((trig == CLIC_TRIG_EDGE_POS && !old_level && new_level) ||
        (trig == CLIC_TRIG_EDGE_NEG && old_level && !new_level)) {
        s->irq_edge_pending |= BIT_ULL(line);
    }
}

static bool line_is_pending(const ESPClicState *s, int line)
{
    if (line <= 0 || line > ESP_CLIC_CPU_INT_COUNT) {
        return false;
    }
    if (line_is_edge(s, line)) {
        return BIT_SET(s->irq_edge_pending, line) != 0;
    }
    return get_output_line_level(s, line) != 0;
}

static bool line_should_assert(const ESPClicState *s, int line)
{
    if (line <= 0 || line > ESP_CLIC_CPU_INT_COUNT) {
        return false;
    }
    return BIT_SET(s->irq_enabled, line) && line_is_pending(s, line);
}

static void update_line(ESPClicState *s, int line)
{
    if (line <= 0 || line > ESP_CLIC_CPU_INT_COUNT) {
        return;
    }
    if (line_should_assert(s, line)) {
        qemu_irq_raise(s->out_irqs[line]);
    } else {
        qemu_irq_lower(s->out_irqs[line]);
    }
}

static void refresh_all(ESPClicState *s)
{
    for (uint32_t i = 1; i <= ESP_CLIC_CPU_INT_COUNT; i++) {
        update_line(s, i);
    }
}

static void esp_clic_shv_ack(void *opaque, uint32_t line)
{
    ESPClicState *s = ESP_CLIC(opaque);
    if (line > 0 && line <= ESP_CLIC_CPU_INT_COUNT && line_is_edge(s, line)) {
        s->irq_edge_pending &= ~BIT_ULL(line);
        update_line(s, line);
    }
}

/* ------------------------------------------------------------------ */
/*  GPIO input handler (peripheral sources)                            */
/* ------------------------------------------------------------------ */

static void esp_clic_irq_handler(void *opaque, int n, int level)
{
    ESPClicState *s = ESP_CLIC(opaque);
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    assert(n >= 0 && (uint32_t)n < cls->num_inputs);

    level = level ? 1 : 0;
    const int former_level = LEVELS_SET(s->irq_levels, n) ? 1 : 0;
    if (former_level == level) {
        return;
    }

    const int line = source_line(s, n);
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

/* ------------------------------------------------------------------ */
/*  Region 0 — Interrupt mapping and status registers                  */
/* ------------------------------------------------------------------ */

uint32_t esp_clic_read_status_word(const ESPClicState *s, uint32_t word)
{
    assert(word / 2 < ESP_CLIC_LEVEL_WORDS);
    return (uint32_t)(s->irq_levels[word / 2] >> ((word % 2) * 32));
}

void esp_clic_map_set_source(ESPClicState *s, uint32_t idx, uint64_t value)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    assert(idx < cls->num_inputs);

    const uint8_t old_line = source_line(s, idx);
    const uint8_t new_line = value & CLIC_MAP_LINE_MASK;
    const uint16_t raw = value & cls->map_write_mask;

    if (old_line != new_line) {
        const int old_prev = get_output_line_level(s, old_line);
        const int new_prev = get_output_line_level(s, new_line);
        s->irq_map[idx] = raw;
        const int old_now = get_output_line_level(s, old_line);
        const int new_now = get_output_line_level(s, new_line);
        maybe_latch_edge(s, old_line, old_prev, old_now);
        maybe_latch_edge(s, new_line, new_prev, new_now);
        update_line(s, old_line);
        update_line(s, new_line);
    } else {
        s->irq_map[idx] = raw;
    }
}

static uint64_t esp_clic_default_map_read(ESPClicState *s, hwaddr addr,
                                          unsigned int size)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (idx < cls->num_inputs) {
        return s->irq_map[idx];
    }
    if (cls->status_words > 0 &&
        addr >= cls->status_offset &&
        addr < cls->status_offset + cls->status_words * sizeof(uint32_t)) {
        const uint32_t word = (addr - cls->status_offset) / sizeof(uint32_t);
        return esp_clic_read_status_word(s, word);
    }
    if (cls->date_offset && addr == cls->date_offset) {
        return cls->date_value;
    }
    return 0;
}

static void esp_clic_default_map_write(ESPClicState *s, hwaddr addr,
                                       uint64_t value, unsigned int size)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (idx < cls->num_inputs) {
        esp_clic_map_set_source(s, idx, value);
    }
}

static uint64_t esp_clic_map_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESPClicState *s = ESP_CLIC(opaque);
    return ESP_CLIC_GET_CLASS(s)->map_read(s, addr, size);
}

static void esp_clic_map_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned int size)
{
    ESPClicState *s = ESP_CLIC(opaque);
    ESP_CLIC_GET_CLASS(s)->map_write(s, addr, value, size);
}

static const MemoryRegionOps esp_clic_map_ops = {
    .read = esp_clic_map_read,
    .write = esp_clic_map_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ------------------------------------------------------------------ */
/*  Region 1 & 2 — CLIC registers (M-mode and optional S-mode)         */
/* ------------------------------------------------------------------ */

static uint64_t clic_read_common(ESPClicState *s, hwaddr addr,
                                 unsigned int size, bool smode)
{
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(s);

    if (addr < CLIC_CONFIG_OFF + 4) {
        uint32_t val = smode ? (s->clic_config & CLIC_CFG_SCLIC_MASK)
                             : s->clic_config;
        return val >> ((addr & 3) * 8);
    } else if (addr >= CLIC_INFO_OFF && addr < CLIC_INFO_OFF + 4) {
        uint32_t val = smode ? 0 : cls->clic_info;
        return val >> ((addr & 3) * 8);
    } else if (addr >= CLIC_CTRL_OFF &&
               addr < CLIC_CTRL_OFF + ESP_CLIC_NUM_INT * 4) {
        uint32_t line = (addr - CLIC_CTRL_OFF) / 4;
        if (line > 0 && line < ESP_CLIC_NUM_INT) {
            if (smode && !line_is_smode(s, line)) {
                return 0;
            }
            uint8_t ip = line_is_pending(s, line) ? 1u : 0u;
            uint8_t ie = (line <= ESP_CLIC_CPU_INT_COUNT &&
                          BIT_SET(s->irq_enabled, line)) ? 1u : 0u;
            uint8_t attr = sanitize_attr(s, (s->clic_ctrl[line] >> 16) & 0xFFu);
            uint8_t ctl = ((line <= ESP_CLIC_CPU_INT_COUNT)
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

static void clic_write_ctrl(ESPClicState *s, hwaddr addr, uint64_t value,
                            unsigned int size, bool smode)
{
    const uint32_t base = addr & ~3u;
    const uint32_t line = (base - CLIC_CTRL_OFF) / 4;
    if (line == 0 || line >= ESP_CLIC_NUM_INT ||
        line > ESP_CLIC_CPU_INT_COUNT) {
        return;
    }
    if (smode && !line_is_smode(s, line)) {
        return;
    }

    /*
     * ROM and IDF access CLIC entries with byte stores (IP, IE, ATTR, CTL).
     * Merge sub-word writes into the 32-bit control word.
     */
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
            const uint8_t old_mode = (old >> 16) & CLIC_ATTR_MODE_MASK;
            uint8_t new_mode = old_mode;
            if (!smode) {
                const uint32_t nmbits = extract32(s->clic_config,
                                                  CLIC_CFG_NMBITS_SHIFT, 2);
                if (nmbits == 1) {
                    new_mode = (byte_val & 0x80u) | (old_mode & 0x40u);
                } else if (nmbits >= 2) {
                    new_mode = byte_val & CLIC_ATTR_MODE_MASK;
                }
            }
            byte_val = new_mode | (byte_val & CLIC_ATTR_WRITABLE_MASK);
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
        esp_cpu_clic_set_line(s->cpu, line,
                              sanitize_attr(s, (cur >> 16) & 0xFFu),
                              s->irq_prio[line]);
    }

    update_line(s, line);
}

static void clic_write_common(ESPClicState *s, hwaddr addr, uint64_t value,
                              unsigned int size, bool smode)
{
    if (addr < CLIC_CONFIG_OFF + 4) {
        const uint32_t shift = (addr & 3) * 8;
        const uint32_t mask = (size >= 4)
                              ? 0xFFFFFFFFu
                              : (((1u << (size * 8)) - 1u) << shift);
        const uint32_t merged = (s->clic_config & ~mask) |
                                (((uint32_t)value << shift) & mask);

        if (smode) {
            const uint32_t s_fields = sanitize_clic_config(s, merged) &
                                      CLIC_CFG_SCLIC_MASK;
            s->clic_config = (s->clic_config & ~CLIC_CFG_SCLIC_MASK) |
                             s_fields;
        } else {
            s->clic_config = sanitize_clic_config(s, merged);
            if (s->cpu) {
                esp_cpu_clic_set_cfg(s->cpu,
                                     extract32(s->clic_config,
                                               CLIC_CFG_NMBITS_SHIFT, 2));
                for (uint32_t i = 1; i <= ESP_CLIC_CPU_INT_COUNT; i++) {
                    uint8_t attr = sanitize_attr(s,
                                                 (s->clic_ctrl[i] >> 16) &
                                                 0xFFu);
                    esp_cpu_clic_set_line(s->cpu, i, attr, s->irq_prio[i]);
                }
            }
            refresh_all(s);
        }
    } else if (addr >= CLIC_CTRL_OFF &&
               addr < CLIC_CTRL_OFF + ESP_CLIC_NUM_INT * 4) {
        clic_write_ctrl(s, addr, value, size, smode);
    }
}

static uint64_t esp_clic_read(void *opaque, hwaddr addr, unsigned int size)
{
    return clic_read_common(ESP_CLIC(opaque), addr, size, false);
}

static void esp_clic_write(void *opaque, hwaddr addr, uint64_t value,
                           unsigned int size)
{
    clic_write_common(ESP_CLIC(opaque), addr, value, size, false);
}

static uint64_t esp_sclic_read(void *opaque, hwaddr addr, unsigned int size)
{
    return clic_read_common(ESP_CLIC(opaque), addr, size, true);
}

static void esp_sclic_write(void *opaque, hwaddr addr, uint64_t value,
                            unsigned int size)
{
    clic_write_common(ESP_CLIC(opaque), addr, value, size, true);
}

static const MemoryRegionOps esp_clic_ops = {
    .read = esp_clic_read,
    .write = esp_clic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

static const MemoryRegionOps esp_sclic_ops = {
    .read = esp_sclic_read,
    .write = esp_sclic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .impl = {
        .min_access_size = 1,
        .max_access_size = 4,
    },
};

/* ------------------------------------------------------------------ */
/*  QOM lifecycle                                                      */
/* ------------------------------------------------------------------ */

static void esp_clic_reset_hold(Object *obj, ResetType type)
{
    ESPClicState *s = ESP_CLIC(obj);

    memset(s->irq_map, 0, sizeof(s->irq_map));
    for (int i = 0; i <= ESP_CLIC_CPU_INT_COUNT; i++) {
        s->irq_prio[i] = CLIC_CTL_PAD_MASK;
    }
    s->clic_ctrl[0] = 0;
    for (int i = 1; i < ESP_CLIC_NUM_INT; i++) {
        s->clic_ctrl[i] = CLIC_CTRL_RESET_VALUE;
    }
    memset(s->irq_levels, 0, sizeof(s->irq_levels));
    s->clic_config = 0;
    s->irq_enabled = 0;
    s->irq_edge_pending = 0;
    for (int i = 0; i <= ESP_CLIC_CPU_INT_COUNT; i++) {
        qemu_irq_lower(s->out_irqs[i]);
    }

    /*
     * Preload mie so direct-loaded images that bypass the BootROM still start
     * with external IRQs unmasked.
     */
    if (s->cpu) {
        esp_cpu_clic_set_cfg(s->cpu, 0);
        riscv_csr_write(&s->cpu->parent_obj.env, CSR_MIE, 0xFFFFFFFFu);
    }
}

static void esp_clic_realize(DeviceState *dev, Error **errp)
{
    ESPClicState *s = ESP_CLIC(dev);

    if (s->cpu) {
        esp_cpu_set_clic_shv_ack_cb(s->cpu, esp_clic_shv_ack, s);
    }
    esp_clic_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}

static void esp_clic_init(Object *obj)
{
    ESPClicState *s = ESP_CLIC(obj);
    const ESPClicClass *cls = ESP_CLIC_GET_CLASS(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);
    const char *type_name = object_get_typename(obj);
    g_autofree char *map_name = g_strdup_printf("%s.map", type_name);
    g_autofree char *clic_name = g_strdup_printf("%s.clic", type_name);

    assert(cls->num_inputs > 0 && cls->num_inputs <= ESP_CLIC_MAX_INPUTS);
    assert((cls->status_words + 1) / 2 <= ESP_CLIC_LEVEL_WORDS);
    assert(cls->output_irq_name != NULL);

    memory_region_init_io(&s->map_iomem, obj, &esp_clic_map_ops, s,
                          map_name, cls->map_io_size);
    sysbus_init_mmio(sbd, &s->map_iomem);

    memory_region_init_io(&s->clic_iomem, obj, &esp_clic_ops, s,
                          clic_name, cls->clic_io_size);
    sysbus_init_mmio(sbd, &s->clic_iomem);

    if (cls->has_smode) {
        g_autofree char *sclic_name = g_strdup_printf("%s.sclic", type_name);
        memory_region_init_io(&s->sclic_iomem, obj, &esp_sclic_ops, s,
                              sclic_name, cls->clic_io_size);
        sysbus_init_mmio(sbd, &s->sclic_iomem);
    }

    qdev_init_gpio_in(DEVICE(s), esp_clic_irq_handler, cls->num_inputs);
    qdev_init_gpio_out_named(DEVICE(s), s->out_irqs,
                             cls->output_irq_name,
                             ESP_CLIC_CPU_INT_COUNT + 1);
}

static Property esp_clic_props[] = {
    DEFINE_PROP_LINK("cpu", ESPClicState, cpu,
                     TYPE_ESP_RISCV_CPU, EspRISCVCPU *),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp_clic_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    ESPClicClass *cls = ESP_CLIC_CLASS(klass);

    rc->phases.hold = esp_clic_reset_hold;
    dc->realize = esp_clic_realize;
    device_class_set_props(dc, esp_clic_props);

    cls->map_io_size = ESP_CLIC_DEFAULT_MAP_IO_SIZE;
    cls->clic_io_size = ESP_CLIC_DEFAULT_CLIC_IO_SIZE;
    cls->map_write_mask = CLIC_MAP_LINE_MASK;
    cls->clic_info = ESP_CLIC_INFO_DEFAULT;
    cls->map_read = esp_clic_default_map_read;
    cls->map_write = esp_clic_default_map_write;
}

static const TypeInfo esp_clic_info = {
    .name = TYPE_ESP_CLIC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESPClicState),
    .instance_init = esp_clic_init,
    .class_size = sizeof(ESPClicClass),
    .class_init = esp_clic_class_init,
    .abstract = true,
};

static void esp_clic_register_types(void)
{
    type_register_static(&esp_clic_info);
}

type_init(esp_clic_register_types)

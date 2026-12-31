/*
 * Shared ESP RISC-V Interrupt Matrix + PLIC MX base class
 *
 * Region 0 — interrupt source-to-CPU-line mapping and INTR_STATUS registers
 * Region 1 — PLIC MX enable, type, clear, EIP status, priority, and threshold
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
#include "hw/riscv/esp_plic.h"

#define BIT_SET(reg, bit)       ((reg) & BIT(bit))

#define LEVELS_SET(a, b)        ((a)[(b) / 64] &  (1ULL << ((b) % 64)))
#define LEVELS_RAISE(a, b)      do { \
        (a)[(b) / 64] |= (1ULL << ((b) % 64)); \
    } while (0)
#define LEVELS_LOWER(a, b)      do { \
        (a)[(b) / 64] &= ~(1ULL << ((b) % 64)); \
    } while (0)

#define PLIC_ENABLE_OFF         0x00
#define PLIC_TYPE_OFF           0x04
#define PLIC_CLEAR_OFF          0x08
#define PLIC_EIP_OFF            0x0C
#define PLIC_PRI_START          0x10
#define PLIC_PRI_END            0x90   /* 32 x 4 = 0x80; 0x10 + 0x80 = 0x90 */
#define PLIC_THRESH_OFF         0x90

/* PLIC bitmaps mask bit 0 to 0 on silicon; EIP is not gated by CPU mie. */
#define PLIC_LINE_MASK          0xFFFFFFFEu
#define PLIC_MAP_LINE_MASK      0x1Fu

/* ------------------------------------------------------------------ */
/*  Core interrupt logic                                               */
/* ------------------------------------------------------------------ */

static int get_output_line_level(const ESPPlicState *s, int line)
{
    const ESPPlicClass *cls = ESP_PLIC_GET_CLASS(s);

    if (line <= 0 || line > ESP_PLIC_CPU_INT_COUNT) {
        return 0;
    }
    for (uint32_t i = 0; i < cls->num_inputs; i++) {
        if (s->irq_map[i] == line && LEVELS_SET(s->irq_levels, i)) {
            return 1;
        }
    }
    return 0;
}

static void maybe_latch_edge(ESPPlicState *s, int line,
                             int old_level, int new_level)
{
    if (line <= 0 || line > ESP_PLIC_CPU_INT_COUNT || old_level || !new_level) {
        return;
    }
    if (BIT_SET(s->irq_type, line) && BIT_SET(s->irq_enabled, line)) {
        s->irq_edge_pending |= BIT(line);
    }
}

static void maybe_clear_edge(ESPPlicState *s, int line)
{
    if (line <= 0 || line > ESP_PLIC_CPU_INT_COUNT) {
        return;
    }
    /* CLEAR_REG clears a line once claimed by the CPU, or when disabled. */
    if (BIT_SET(s->irq_type, line) && BIT_SET(s->irq_clear, line) &&
        (!BIT_SET(s->irq_enabled, line) ||
         BIT_SET(s->irq_edge_claimed, line))) {
        s->irq_edge_pending &= ~BIT(line);
        s->irq_edge_claimed &= ~BIT(line);
    }
}

static bool line_is_pending(const ESPPlicState *s, int line)
{
    if (line <= 0 || line > ESP_PLIC_CPU_INT_COUNT) {
        return false;
    }
    if (BIT_SET(s->irq_type, line)) {
        return BIT_SET(s->irq_edge_pending, line) != 0;
    }
    return get_output_line_level(s, line) != 0;
}

static bool line_eip_active(const ESPPlicState *s, int line)
{
    if (line <= 0 || line > ESP_PLIC_CPU_INT_COUNT) {
        return false;
    }
    return BIT_SET(s->irq_enabled, line) &&
           line_is_pending(s, line) &&
           (s->irq_prio[line] >= s->irq_thres);
}

static bool line_should_assert(const ESPPlicState *s, int line)
{
    /*
     * Assertion requires both PLIC_MXINT_ENABLE_REG and the matching mie CSR
     * bit (tracked in cpu->mie_enabled by target/riscv/esp_cpu.c).
     */
    return line_eip_active(s, line) &&
           (!s->cpu || BIT_SET(s->cpu->mie_enabled, line));
}

static void update_line(ESPPlicState *s, int line)
{
    if (line <= 0 || line > ESP_PLIC_CPU_INT_COUNT) {
        return;
    }
    if (line_should_assert(s, line)) {
        qemu_irq_raise(s->out_irqs[line]);
    } else {
        qemu_irq_lower(s->out_irqs[line]);
    }
}

static void refresh_all(ESPPlicState *s)
{
    for (uint32_t i = 1; i <= ESP_PLIC_CPU_INT_COUNT; i++) {
        update_line(s, i);
    }
}

static void esp_plic_claim(void *opaque, uint32_t line)
{
    ESPPlicState *s = ESP_PLIC(opaque);

    if (line > 0 && line <= ESP_PLIC_CPU_INT_COUNT &&
        BIT_SET(s->irq_type, line) && BIT_SET(s->irq_edge_pending, line)) {
        s->irq_edge_claimed |= BIT(line);
        maybe_clear_edge(s, line);
        update_line(s, line);
    }
}

/* ------------------------------------------------------------------ */
/*  GPIO input handler (peripheral sources)                            */
/* ------------------------------------------------------------------ */

static void esp_plic_irq_handler(void *opaque, int n, int level)
{
    ESPPlicState *s = ESP_PLIC(opaque);
    const ESPPlicClass *cls = ESP_PLIC_GET_CLASS(s);
    assert(n >= 0 && (uint32_t)n < cls->num_inputs);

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

/* ------------------------------------------------------------------ */
/*  Region 0 — Interrupt mapping and status registers                  */
/* ------------------------------------------------------------------ */

static uint64_t esp_plic_map_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESPPlicState *s = ESP_PLIC(opaque);
    const ESPPlicClass *cls = ESP_PLIC_GET_CLASS(s);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (idx < cls->num_inputs) {
        return s->irq_map[idx];
    }
    if (cls->status_words > 0 &&
        addr >= cls->status_offset &&
        addr < cls->status_offset + cls->status_words * sizeof(uint32_t)) {
        const uint32_t word = (addr - cls->status_offset) / sizeof(uint32_t);
        return (uint32_t)(s->irq_levels[word / 2] >> ((word % 2) * 32));
    }
    return 0;
}

static void esp_plic_map_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned int size)
{
    ESPPlicState *s = ESP_PLIC(opaque);
    const ESPPlicClass *cls = ESP_PLIC_GET_CLASS(s);
    const uint32_t idx = addr / sizeof(uint32_t);

    if (idx < cls->num_inputs) {
        const uint8_t old_line = s->irq_map[idx];
        const uint8_t new_line = value & PLIC_MAP_LINE_MASK;
        if (old_line != new_line) {
            const int new_prev = get_output_line_level(s, new_line);
            s->irq_map[idx] = new_line;
            const int new_now = get_output_line_level(s, new_line);
            maybe_latch_edge(s, new_line, new_prev, new_now);
            update_line(s, old_line);
            update_line(s, new_line);
        }
    }
}

static const MemoryRegionOps esp_plic_map_ops = {
    .read = esp_plic_map_read,
    .write = esp_plic_map_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ------------------------------------------------------------------ */
/*  Region 1 — PLIC MX registers                                       */
/* ------------------------------------------------------------------ */

static uint32_t compute_eip(const ESPPlicState *s)
{
    uint32_t eip = 0;
    for (int i = 1; i <= ESP_PLIC_CPU_INT_COUNT; i++) {
        if (line_eip_active(s, i)) {
            eip |= BIT(i);
        }
    }
    return eip;
}

static uint64_t esp_plic_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESPPlicState *s = ESP_PLIC(opaque);

    if (addr == PLIC_ENABLE_OFF) {
        return s->irq_enabled;
    } else if (addr == PLIC_TYPE_OFF) {
        return s->irq_type;
    } else if (addr == PLIC_CLEAR_OFF) {
        return s->irq_clear;
    } else if (addr == PLIC_EIP_OFF) {
        return compute_eip(s);
    } else if (addr >= PLIC_PRI_START && addr < PLIC_PRI_END) {
        uint32_t line = (addr - PLIC_PRI_START) / 4;
        if (line <= ESP_PLIC_CPU_INT_COUNT) {
            return s->irq_prio[line];
        }
    } else if (addr == PLIC_THRESH_OFF) {
        return s->irq_thres;
    }
    return 0;
}

static void esp_plic_write(void *opaque, hwaddr addr, uint64_t value,
                           unsigned int size)
{
    ESPPlicState *s = ESP_PLIC(opaque);

    if (addr == PLIC_ENABLE_OFF) {
        const uint32_t prev = s->irq_enabled;
        s->irq_enabled = (uint32_t)value & PLIC_LINE_MASK;
        for (int i = 1; i <= ESP_PLIC_CPU_INT_COUNT; i++) {
            if ((s->irq_enabled & BIT(i)) != (prev & BIT(i))) {
                if (!BIT_SET(s->irq_enabled, i)) {
                    maybe_clear_edge(s, i);
                }
                update_line(s, i);
            }
        }
    } else if (addr == PLIC_TYPE_OFF) {
        const uint32_t prev = s->irq_type;
        s->irq_type = (uint32_t)value & PLIC_LINE_MASK;
        for (int i = 1; i <= ESP_PLIC_CPU_INT_COUNT; i++) {
            const bool was_edge = BIT_SET(prev, i) != 0;
            const bool now_edge = BIT_SET(s->irq_type, i) != 0;
            if (was_edge == now_edge) {
                continue;
            }
            s->irq_edge_claimed &= ~BIT(i);
            if (!was_edge && now_edge &&
                BIT_SET(s->irq_enabled, i) &&
                get_output_line_level(s, i) != 0) {
                s->irq_edge_pending |= BIT(i);
            } else {
                s->irq_edge_pending &= ~BIT(i);
            }
            update_line(s, i);
        }
    } else if (addr == PLIC_CLEAR_OFF) {
        s->irq_clear = (uint32_t)value & PLIC_LINE_MASK;
        for (int i = 1; i <= ESP_PLIC_CPU_INT_COUNT; i++) {
            if (BIT_SET(s->irq_clear, i)) {
                maybe_clear_edge(s, i);
                update_line(s, i);
            }
        }
    } else if (addr >= PLIC_PRI_START && addr < PLIC_PRI_END) {
        uint32_t line = (addr - PLIC_PRI_START) / 4;
        if (line <= ESP_PLIC_CPU_INT_COUNT) {
            s->irq_prio[line] = value & 0xf;
            if (s->cpu && line > 0) {
                esp_cpu_set_irq_prio(s->cpu, line, s->irq_prio[line]);
            }
            update_line(s, line);
        }
    } else if (addr == PLIC_THRESH_OFF) {
        const uint8_t prio = value & 0xf;
        if (prio != s->irq_thres) {
            s->irq_thres = prio;
            refresh_all(s);
        }
    }
}

static const MemoryRegionOps esp_plic_ops = {
    .read = esp_plic_read,
    .write = esp_plic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ------------------------------------------------------------------ */
/*  QOM lifecycle                                                      */
/* ------------------------------------------------------------------ */

static void esp_plic_mie_changed(void *opaque)
{
    ESPPlicState *s = ESP_PLIC(opaque);
    refresh_all(s);
}

static void esp_plic_reset_hold(Object *obj, ResetType type)
{
    ESPPlicState *s = ESP_PLIC(obj);

    memset(s->irq_map, 0, sizeof(s->irq_map));
    memset(s->irq_prio, 0, sizeof(s->irq_prio));
    memset(s->irq_levels, 0, sizeof(s->irq_levels));
    s->irq_thres = 0;
    s->irq_enabled = 0;
    s->irq_type = 0;
    s->irq_clear = 0;
    s->irq_edge_pending = 0;
    s->irq_edge_claimed = 0;
    for (int i = 0; i <= ESP_PLIC_CPU_INT_COUNT; i++) {
        if (s->cpu && i > 0) {
            esp_cpu_set_irq_prio(s->cpu, i, 0);
        }
        qemu_irq_lower(s->out_irqs[i]);
    }

    /*
     * Preload mie so direct-loaded images that bypass the BootROM still start
     * with external IRQs unmasked.
     */
    if (s->cpu) {
        riscv_csr_write(&s->cpu->parent_obj.env, CSR_MIE, 0xFFFFFFFFu);
    }
}

static void esp_plic_realize(DeviceState *dev, Error **errp)
{
    ESPPlicState *s = ESP_PLIC(dev);

    if (s->cpu) {
        esp_cpu_set_mie_changed_cb(s->cpu, esp_plic_mie_changed, s);
        esp_cpu_set_intc_claim_cb(s->cpu, esp_plic_claim, s);
    }
    esp_plic_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}

static void esp_plic_init(Object *obj)
{
    ESPPlicState *s = ESP_PLIC(obj);
    const ESPPlicClass *cls = ESP_PLIC_GET_CLASS(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);
    const char *type_name = object_get_typename(obj);
    g_autofree char *map_name = g_strdup_printf("%s.map", type_name);
    g_autofree char *plic_name = g_strdup_printf("%s.plic", type_name);

    assert(cls->num_inputs > 0 && cls->num_inputs <= ESP_PLIC_MAX_INPUTS);
    assert((cls->status_words + 1) / 2 <= ESP_PLIC_LEVEL_WORDS);
    assert(cls->output_irq_name != NULL);

    memory_region_init_io(&s->map_iomem, obj, &esp_plic_map_ops, s,
                          map_name, cls->map_io_size);
    sysbus_init_mmio(sbd, &s->map_iomem);

    memory_region_init_io(&s->plic_iomem, obj, &esp_plic_ops, s,
                          plic_name, cls->plic_io_size);
    sysbus_init_mmio(sbd, &s->plic_iomem);

    qdev_init_gpio_in(DEVICE(s), esp_plic_irq_handler, cls->num_inputs);
    qdev_init_gpio_out_named(DEVICE(s), s->out_irqs,
                             cls->output_irq_name,
                             ESP_PLIC_CPU_INT_COUNT + 1);
}

static Property esp_plic_props[] = {
    DEFINE_PROP_LINK("cpu", ESPPlicState, cpu,
                     TYPE_ESP_RISCV_CPU, EspRISCVCPU *),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp_plic_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    ESPPlicClass *cls = ESP_PLIC_CLASS(klass);

    rc->phases.hold = esp_plic_reset_hold;
    dc->realize = esp_plic_realize;
    device_class_set_props(dc, esp_plic_props);

    cls->map_io_size = ESP_PLIC_DEFAULT_MAP_IO_SIZE;
    cls->plic_io_size = ESP_PLIC_DEFAULT_PLIC_IO_SIZE;
}

static const TypeInfo esp_plic_info = {
    .name = TYPE_ESP_PLIC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESPPlicState),
    .instance_init = esp_plic_init,
    .class_size = sizeof(ESPPlicClass),
    .class_init = esp_plic_class_init,
    .abstract = true,
};

static void esp_plic_register_types(void)
{
    type_register_static(&esp_plic_info);
}

type_init(esp_plic_register_types)

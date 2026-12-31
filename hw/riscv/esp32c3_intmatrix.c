/*
 * ESP32-C3 Interrupt Matrix
 *
 * Copyright (c) 2023 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/queue.h"
#include "qemu/timer.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "hw/hw.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/riscv/riscv_hart.h"
#include "hw/riscv/esp32c3_intmatrix.h"
#include "esp_cpu.h"

#define INTMATRIX_DEBUG     0
#define INTMATRIX_WARNING   0

#define BIT_SET(reg, bit)   ((reg) & BIT(bit))


static int esp32c3_get_output_line_level(ESP32C3IntMatrixState *s, int line)
{
    int level_shared = 0;

    if (line <= 0 || line > ESP32C3_CPU_INT_COUNT) {
        return 0;
    }

    for (int i = 0; level_shared == 0 && i < ESP32C3_INT_MATRIX_INPUTS; i++) {
        const uint_fast8_t mapped = s->irq_map[i];
        if (mapped == line && (s->irq_levels & BIT_ULL(i))) {
            level_shared |= 1;
        }
    }

    return level_shared;
}

static void esp32c3_maybe_latch_edge(ESP32C3IntMatrixState *s, int line,
                                     int old_level, int new_level)
{
    if (line <= 0 || line > ESP32C3_CPU_INT_COUNT || old_level || !new_level) {
        return;
    }
    if (BIT_SET(s->irq_type, line) && BIT_SET(s->irq_enabled, line)) {
        s->irq_edge_pending |= BIT(line);
    }
}

static void esp32c3_maybe_clear_edge(ESP32C3IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32C3_CPU_INT_COUNT) {
        return;
    }
    /* CLEAR_REG clears a line once claimed by the CPU, or when disabled. */
    if (BIT_SET(s->irq_type, line) && BIT_SET(s->irq_clear, line) &&
        (!BIT_SET(s->irq_enabled, line) || BIT_SET(s->irq_edge_claimed, line))) {
        s->irq_edge_pending &= ~BIT(line);
        s->irq_edge_claimed &= ~BIT(line);
    }
}

static bool esp32c3_line_is_pending(ESP32C3IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32C3_CPU_INT_COUNT) {
        return false;
    }
    if (BIT_SET(s->irq_type, line)) {
        return BIT_SET(s->irq_edge_pending, line) != 0;
    }
    return esp32c3_get_output_line_level(s, line) != 0;
}

static bool esp32c3_intmatrix_line_should_assert(ESP32C3IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32C3_CPU_INT_COUNT) {
        return false;
    }

    return BIT_SET(s->irq_enabled, line) &&
           esp32c3_line_is_pending(s, line) &&
           (s->irq_prio[line] >= s->irq_thres);
}

static uint32_t esp32c3_compute_eip(ESP32C3IntMatrixState *s)
{
    uint32_t eip = 0;

    for (int i = 1; i <= ESP32C3_CPU_INT_COUNT; i++) {
        if (esp32c3_intmatrix_line_should_assert(s, i)) {
            eip |= BIT(i);
        }
    }

    return eip;
}

static void esp32c3_intmatrix_update_line(ESP32C3IntMatrixState *s, int line)
{
    if (line <= 0 || line > ESP32C3_CPU_INT_COUNT) {
        return;
    }

    const bool assert_line = esp32c3_intmatrix_line_should_assert(s, line);

    if (assert_line) {
        qemu_irq_raise(s->out_irqs[line]);
    } else {
        qemu_irq_lower(s->out_irqs[line]);
    }
}

static void esp32c3_intmatrix_refresh_all(ESP32C3IntMatrixState *s)
{
    for (uint32_t i = 1; i <= ESP32C3_CPU_INT_COUNT; i++) {
        esp32c3_intmatrix_update_line(s, i);
    }
}

static void esp32c3_intmatrix_claim(void *opaque, uint32_t line)
{
    ESP32C3IntMatrixState *s = ESP32C3_INTMATRIX(opaque);

    if (line > 0 && line <= ESP32C3_CPU_INT_COUNT &&
        BIT_SET(s->irq_type, line) && BIT_SET(s->irq_edge_pending, line)) {
        s->irq_edge_claimed |= BIT(line);
        esp32c3_maybe_clear_edge(s, line);
        esp32c3_intmatrix_update_line(s, line);
    }
}


static void esp32c3_intmatrix_irq_handler(void *opaque, int n, int level)
{
    ESP32C3IntMatrixState *s = ESP32C3_INTMATRIX(opaque);

    /* Update the level mirror */
    assert(n < ESP32C3_INT_MATRIX_INPUTS);

    /* Make sure level is 0 or 1 */
    level = level ? 1 : 0;

    /* Save the former level of the pin */
    const int former_level = (s->irq_levels & BIT_ULL(n)) ? 1 : 0;
    if (former_level == level) {
        return;
    }

    const int line = s->irq_map[n];
    const int old_out = esp32c3_get_output_line_level(s, line);

    if (level) {
        s->irq_levels |= BIT_ULL(n);
    } else {
        s->irq_levels &= ~BIT_ULL(n);
    }

    const int new_out = esp32c3_get_output_line_level(s, line);
    esp32c3_maybe_latch_edge(s, line, old_out, new_out);
    esp32c3_intmatrix_update_line(s, line);
}

static uint64_t esp32c3_intmatrix_read(void* opaque, hwaddr addr, unsigned int size)
{
    ESP32C3IntMatrixState *s = ESP32C3_INTMATRIX(opaque);
    const uint32_t index = addr / sizeof(uint32_t);
    uint32_t r = 0;

    if (index < ESP32C3_INT_MATRIX_INPUTS) {
        r = s->irq_map[index];
    } else if (index >= ESP32C3_INTMATRIX_IO_STATUS_START &&
               index < ESP32C3_INTMATRIX_IO_STATUS_END) {
        /* Raw source levels, whatever the mapping. Read-only. */
        r = s->irq_levels >> ((index - ESP32C3_INTMATRIX_IO_STATUS_START) * 32);
    } else if (index >= ESP32C3_INTMATRIX_IO_PRIO_START && index < ESP32C3_INTMATRIX_IO_PRIO_END) {
        /* Interrupts start at 1, omit the first entry */
        const uint32_t line = index - ESP32C3_INTMATRIX_IO_PRIO_START + 1;
        r = s->irq_prio[line];
    } else if (index == ESP32C3_INTMATRIX_IO_THRESH_REG) {
        r = s->irq_thres;
    }  else if (index == ESP32C3_INTMATRIX_IO_ENABLE_REG) {
        r = s->irq_enabled;
    } else if (index == ESP32C3_INTMATRIX_IO_TYPE_REG) {
        r = s->irq_type;
    } else if (index == ESP32C3_INTMATRIX_IO_CLEAR_REG) {
        r = s->irq_clear;
    } else if (index == ESP32C3_INTMATRIX_IO_EIP_REG) {
        r = esp32c3_compute_eip(s);
    } else {
#if INTMATRIX_WARNING
        /* Other registers are not supported yet */
        warn_report("[INTMATRIX] Unsupported read to %08lx\n", addr);
#endif
    }

    return r;
}

static void esp32c3_intmatrix_write(void* opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    ESP32C3IntMatrixState *s = ESP32C3_INTMATRIX(opaque);

    const uint32_t index = addr / sizeof(uint32_t);

    if (index < ESP32C3_INT_MATRIX_INPUTS) {
        const uint8_t old_line = s->irq_map[index];
        const uint8_t new_line = (value & 0x1f);
        if (old_line != new_line) {
            const int new_prev = esp32c3_get_output_line_level(s, new_line);
            s->irq_map[index] = new_line;
#if INTMATRIX_DEBUG
            info_report("\x1b[31m[INTMATRIX] Mapping interrupt %d to CPU line %d\x1b[0m\n", index, s->irq_map[index]);
#endif
            const int new_now = esp32c3_get_output_line_level(s, new_line);
            esp32c3_maybe_latch_edge(s, new_line, new_prev, new_now);
            esp32c3_intmatrix_update_line(s, old_line);
            esp32c3_intmatrix_update_line(s, new_line);
        }

    } else if (index >= ESP32C3_INTMATRIX_IO_PRIO_START && index < ESP32C3_INTMATRIX_IO_PRIO_END) {

        const uint8_t priority = value & 0xf;
        const uint32_t line = (index - ESP32C3_INTMATRIX_IO_PRIO_START) + 1;
        s->irq_prio[line] = priority;
        if (s->cpu) {
            esp_cpu_set_irq_prio(s->cpu, line, priority);
        }
#if INTMATRIX_DEBUG
        info_report("\x1b[31m[INTMATRIX] Priority of line %d set to %d\x1b[0m\n", line, priority);
#endif
        /* Check if the new priority interrupts the CPU */
        esp32c3_intmatrix_update_line(s, line);

    } else if (index == ESP32C3_INTMATRIX_IO_THRESH_REG) {

        const uint8_t priority = value & 0xf;

        /**
         * If the new priority is the same as the former one, nothing must be done.
         * Else, this could result in an infinite loop. Let's say we have an interrupt source
         * that is mapped to a CPU line, its threshold is 2, the CPU threshold is 3.
         * When the interrupt source is asserted, no interrupt is triggered, because the line's
         * priority is lower than the threshold but the its pending bit is set .
         * As soon as the threshold is lowered to 2 or 1, the interrupt will be triggered because
         * its pending bit is set.
         * NOTE THAT THE PENDING BIT IS STILL SET BECAUSE THE SOURCE IS STILL ASSERTED!
         * As such, if the CPU sets the threshold to the same value, the function
         * `esp32c3_intmatrix_core_prio_changed` called below would re-schedule the same interrupt.
         */
        if (priority != s->irq_thres) {
            s->irq_thres = priority;
#if INTMATRIX_DEBUG
            info_report("\x1b[31m[INTMATRIX] Setting CPU IRQ threshold to %d\x1b[0m", priority);
#endif
            esp32c3_intmatrix_refresh_all(s);
        }

    } else if (index == ESP32C3_INTMATRIX_IO_ENABLE_REG) {
        /* Check if any bit has changed status */
        const uint32_t prev = s->irq_enabled;
        s->irq_enabled = (uint32_t)value;
        /* Interrupts start at 1, up to ESP32C3_CPU_INT_COUNT */
        for (int i = 1; i <= ESP32C3_CPU_INT_COUNT; i++) {
            const uint32_t new_st = s->irq_enabled & BIT(i);
            const uint32_t old_st = prev & BIT(i);
            if (new_st != old_st) {
                if (!new_st) {
                    esp32c3_maybe_clear_edge(s, i);
                }
                esp32c3_intmatrix_update_line(s, i);
            }
        }
    } else if (index == ESP32C3_INTMATRIX_IO_TYPE_REG) {
        const uint32_t prev = s->irq_type;
        s->irq_type = (uint32_t)value;
        for (int i = 1; i <= ESP32C3_CPU_INT_COUNT; i++) {
            const bool was_edge = BIT_SET(prev, i) != 0;
            const bool now_edge = BIT_SET(s->irq_type, i) != 0;
            if (was_edge == now_edge) {
                continue;
            }
            s->irq_edge_claimed &= ~BIT(i);
            if (!was_edge && now_edge &&
                BIT_SET(s->irq_enabled, i) &&
                esp32c3_get_output_line_level(s, i) != 0) {
                s->irq_edge_pending |= BIT(i);
            } else {
                s->irq_edge_pending &= ~BIT(i);
            }
            esp32c3_intmatrix_update_line(s, i);
        }
    } else if (index == ESP32C3_INTMATRIX_IO_CLEAR_REG) {
        s->irq_clear = (uint32_t)value;
        for (int i = 1; i <= ESP32C3_CPU_INT_COUNT; i++) {
            if (BIT_SET(s->irq_clear, i)) {
                esp32c3_maybe_clear_edge(s, i);
                esp32c3_intmatrix_update_line(s, i);
            }
        }
    } else {
#if INTMATRIX_WARNING
        /* Other registers are not supported yet */
        warn_report("[INTMATRIX] Unsupported write to %08lx (%08lx)\n", addr, value);
#endif
    }
}

static const MemoryRegionOps esp_intmatrix_ops = {
    .read =  esp32c3_intmatrix_read,
    .write = esp32c3_intmatrix_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};


static void esp32c3_intmatrix_reset_hold(Object *obj, ResetType type)
{
    ESP32C3IntMatrixState *s = ESP32C3_INTMATRIX(obj);
    RISCVCPU *cpu = &s->cpu->parent_obj;

    memset(s->irq_map, 0, sizeof(s->irq_map));
    memset(s->irq_prio, 0, sizeof(s->irq_prio));
    s->irq_thres = 0;
    s->irq_levels = 0;
    s->irq_type = 0;
    s->irq_clear = 0;
    s->irq_edge_pending = 0;
    s->irq_edge_claimed = 0;
    s->irq_enabled = 0;
    for (int i = 0; i <= ESP32C3_CPU_INT_COUNT; i++) {
        if (s->cpu && i > 0) {
            esp_cpu_set_irq_prio(s->cpu, i, 0);
        }
        qemu_irq_lower(s->out_irqs[i]);
    }

    /* Force the CPU to allow all interrupts */
    riscv_csr_write(&cpu->env, CSR_MIE, BIT(12) - 1);
}


static void esp32c3_intmatrix_realize(DeviceState *dev, Error **errp)
{
    ESP32C3IntMatrixState *s = ESP32C3_INTMATRIX(dev);

    if (s->cpu) {
        esp_cpu_set_intc_claim_cb(s->cpu, esp32c3_intmatrix_claim, s);
    }
    esp32c3_intmatrix_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}


static void esp32c3_intmatrix_init(Object *obj)
{
    ESP32C3IntMatrixState *s = ESP32C3_INTMATRIX(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp_intmatrix_ops, s,
                          TYPE_ESP32C3_INTMATRIX, ESP32C3_INTMATRIX_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);

    qdev_init_gpio_in(DEVICE(s), esp32c3_intmatrix_irq_handler, ESP32C3_INT_MATRIX_INPUTS);
    qdev_init_gpio_out_named(DEVICE(s), s->out_irqs, ESP32C3_INT_MATRIX_OUTPUT_NAME, ESP32C3_CPU_INT_COUNT + 1);
}


static Property esp32c3_intmatrix_properties[] = {
    DEFINE_PROP_LINK("cpu", ESP32C3IntMatrixState, cpu, TYPE_ESP_RISCV_CPU, EspRISCVCPU*),
    DEFINE_PROP_END_OF_LIST(),
};


static void esp32c3_intmatrix_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = esp32c3_intmatrix_reset_hold;
    dc->realize = esp32c3_intmatrix_realize;
    device_class_set_props(dc, esp32c3_intmatrix_properties);
}


static const TypeInfo esp32c3_intmatrix_info = {
    .name = TYPE_ESP32C3_INTMATRIX,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32C3IntMatrixState),
    .instance_init = esp32c3_intmatrix_init,
    .class_init = esp32c3_intmatrix_class_init
};


static void esp32c3_intmatrix_register_types(void)
{
    type_register_static(&esp32c3_intmatrix_info);
}


type_init(esp32c3_intmatrix_register_types)

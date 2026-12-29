/*
 * ESP32-S3 Clocks definition
 *
 * Copyright (c) 2024 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "hw/hw.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/xtensa/esp32s3_clk.h"
#include "hw/xtensa/esp32s3_clk_defs.h"

#define CLOCK_DEBUG      0
#define CLOCK_WARNING    0

static uint32_t esp32s3_read_cpu_intr(ESP32S3ClockState *s, uint32_t index)
{
    return (s->levels >> index) & 1;
}


static void esp32s3_write_cpu_intr(ESP32S3ClockState *s, uint32_t index, uint32_t value)
{
    const uint32_t field = FIELD_EX32(value, SYSTEM_CPU_INTR_FROM_CPU_0, CPU_INTR_FROM_CPU_0);
    if (field) {
        s->levels |= BIT(index);
        qemu_set_irq(s->irqs[index], 1);
    } else {
        s->levels &= ~BIT(index);
        qemu_set_irq(s->irqs[index], 0);
    }
}

static uint32_t esp32s3_clock_get_ext_dev_enc_dec_ctrl(ESP32S3ClockState *s)
{
    return s->sys_ext_dev_enc_dec_ctrl;
}

static bool esp32s3_clock_appcpu_stalled(const ESP32S3ClockState *s)
{
    bool runstall = FIELD_EX32(s->core_1_control_0,
                               SYSTEM_CORE_1_CONTROL_0_REG,
                               CONTROL_CORE_1_RUNSTALL);
    bool clkgate = FIELD_EX32(s->core_1_control_0,
                              SYSTEM_CORE_1_CONTROL_0_REG,
                              CONTROL_CORE_1_CLKGATE_EN);
    bool resetting = FIELD_EX32(s->core_1_control_0,
                                SYSTEM_CORE_1_CONTROL_0_REG,
                                CONTROL_CORE_1_RESETING);
    return runstall || resetting || !clkgate;
}

static uint64_t esp32s3_clock_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32S3ClockState *s = ESP32S3_CLOCK(opaque);
    uint64_t r = 0;

    switch (addr) {
    case A_SYSTEM_CORE_1_CONTROL_0_REG:
        r = s->core_1_control_0;
        break;
    case A_SYSTEM_CORE_1_CONTROL_1_REG:
        r = s->app_cpu_addr;
        break;
        case A_SYSTEM_CPU_PER_CONF:
            r = s->cpuperconf;
            break;
        case A_SYSTEM_PERIP_CLK_EN0:
            r = s->perip_clk_en0;
            break;
        case A_SYSTEM_PERIP_RST_EN0:
            r = s->perip_rst_en0;
            break;
        case A_SYSTEM_SYSCLK_CONF:
            r = s->sysclk;
            break;
        case A_SYSTEM_BT_LPCK_DIV_INT:
            r = s->bt_lpck_div_int;
            break;
        case A_SYSTEM_BT_LPCK_DIV_FRAC:
            r = s->bt_lpck_div_frac;
            break;
        case A_SYSTEM_CPU_INTR_FROM_CPU_0:
        case A_SYSTEM_CPU_INTR_FROM_CPU_1:
        case A_SYSTEM_CPU_INTR_FROM_CPU_2:
        case A_SYSTEM_CPU_INTR_FROM_CPU_3:
            r = esp32s3_read_cpu_intr(s, (addr - A_SYSTEM_CPU_INTR_FROM_CPU_0) / sizeof(uint32_t));
            break;
        case A_SYSTEM_EXTERNAL_DEVICE_ENCRYPT_DECRYPT_CONTROL:
            r = s->sys_ext_dev_enc_dec_ctrl;
            break;
        default:
#if CLOCK_WARNING
            warn_report("[CLOCK] Unsupported read from %08lx\n", addr);
#endif
            break;
    }
    return r;
}

static void esp32s3_clock_write(void *opaque, hwaddr addr, uint64_t value,
                                unsigned int size)
{
    ESP32S3ClockState *s = ESP32S3_CLOCK(opaque);

    switch (addr) {
    case A_SYSTEM_CORE_1_CONTROL_0_REG: {
        uint32_t old = s->core_1_control_0;
        s->core_1_control_0 = value &
            (R_SYSTEM_CORE_1_CONTROL_0_REG_CONTROL_CORE_1_RUNSTALL_MASK |
             R_SYSTEM_CORE_1_CONTROL_0_REG_CONTROL_CORE_1_CLKGATE_EN_MASK |
             R_SYSTEM_CORE_1_CONTROL_0_REG_CONTROL_CORE_1_RESETING_MASK);
        bool old_reset = FIELD_EX32(old, SYSTEM_CORE_1_CONTROL_0_REG,
                                    CONTROL_CORE_1_RESETING);
        bool new_reset = FIELD_EX32(s->core_1_control_0,
                                    SYSTEM_CORE_1_CONTROL_0_REG,
                                    CONTROL_CORE_1_RESETING);
        if (old_reset && !new_reset) {
            qemu_irq_pulse(s->appcpu_reset_req);
        }
        qemu_set_irq(s->appcpu_stall_req, esp32s3_clock_appcpu_stalled(s));
        break;
    }
    case A_SYSTEM_CORE_1_CONTROL_1_REG:
        s->app_cpu_addr = (uint32_t)value;
        break;
    case A_SYSTEM_PERIP_CLK_EN0:
        s->perip_clk_en0 = value;
        break;
    case A_SYSTEM_PERIP_RST_EN0: {
        const uint32_t rising = (uint32_t)value & ~s->perip_rst_en0;
        s->perip_rst_en0 = value;
        if (rising & R_SYSTEM_PERIP_RST_EN0_SPI2_RST_MASK) {
            qemu_irq_pulse(s->gpspi_rst[0]);
        }
        if (rising & R_SYSTEM_PERIP_RST_EN0_SPI3_RST_MASK) {
            qemu_irq_pulse(s->gpspi_rst[1]);
        }
        break;
    }
        case A_SYSTEM_CPU_INTR_FROM_CPU_0:
        case A_SYSTEM_CPU_INTR_FROM_CPU_1:
        case A_SYSTEM_CPU_INTR_FROM_CPU_2:
        case A_SYSTEM_CPU_INTR_FROM_CPU_3:
            esp32s3_write_cpu_intr(s, (addr - A_SYSTEM_CPU_INTR_FROM_CPU_0) / sizeof(uint32_t), value);
            break;
        case A_SYSTEM_EXTERNAL_DEVICE_ENCRYPT_DECRYPT_CONTROL:
            s->sys_ext_dev_enc_dec_ctrl = value;
            break;
        case A_SYSTEM_BT_LPCK_DIV_INT:
            s->bt_lpck_div_int = value & 0xFFF;   /* 12-bit divider */
            break;
        case A_SYSTEM_BT_LPCK_DIV_FRAC:
            s->bt_lpck_div_frac = value & 0x1FFFFFFF;
            break;
        default:
#if CLOCK_WARNING
            warn_report("[CLOCK] Unsupported write to %08lx (%08lx)\n", addr, value);
#endif
            break;
    }
}

static const MemoryRegionOps esp32s3_clock_ops = {
    .read =  esp32s3_clock_read,
    .write = esp32s3_clock_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp32s3_clock_reset_hold(Object *obj, ResetType type)
{
    ESP32S3ClockState *s = ESP32S3_CLOCK(obj);
    /* On board reset, set the proper clocks and dividers */
    s->sysclk = ( 1 << R_SYSTEM_SYSCLK_CONF_PRE_DIV_CNT_SHIFT) |
                (ESP32S3_CLK_SEL_PLL << R_SYSTEM_SYSCLK_CONF_SOC_CLK_SEL_SHIFT) |
                (40 << R_SYSTEM_SYSCLK_CONF_CLK_XTAL_FREQ_SHIFT) |
                ( 1 << R_SYSTEM_SYSCLK_CONF_CLK_DIV_EN_SHIFT);

    /* Divider for PLL clock and APB  frequency */
    s->cpuperconf = (ESP32S3_PERIOD_SEL_80 << R_SYSTEM_CPU_PER_CONF_CPUPERIOD_SEL_SHIFT) |
                    (ESP32S3_FREQ_SEL_PLL_480 << R_SYSTEM_CPU_PER_CONF_PLL_FREQ_SEL_SHIFT);

    /* Bluetooth low-power clock at its reset values: divider 255, fractional
     * divider 1/1, source the internal 8 MHz oscillator. */
    s->bt_lpck_div_int = 0xFF;
    s->bt_lpck_div_frac = 0x02001001;
    s->perip_clk_en0 = 0;
    s->perip_rst_en0 = 0;

    /* Core 1 starts held in reset with its clock gated off. */
    s->core_1_control_0 =
        R_SYSTEM_CORE_1_CONTROL_0_REG_CONTROL_CORE_1_RESETING_MASK;
    s->app_cpu_addr = 0;

    /* Initialize the IRQs */
    s->levels = 0;
    for (int i = 0 ; i < ESP32S3_SYSTEM_CPU_INTR_COUNT; i++) {
        qemu_irq_lower(s->irqs[i]);
    }
    qemu_set_irq(s->appcpu_stall_req, 1);
}

static void esp32s3_clock_realize(DeviceState *dev, Error **errp)
{
    /* Initialize the registers */
    esp32s3_clock_reset_hold(OBJECT(dev), RESET_TYPE_COLD);
}

static void esp32s3_clock_init(Object *obj)
{
    ESP32S3ClockState *s = ESP32S3_CLOCK(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp32s3_clock_ops, s,
                          TYPE_ESP32S3_CLOCK, A_SYSTEM_COMB_PVT_ERR_HVT_SITE3 + sizeof(uint32_t));
    sysbus_init_mmio(sbd, &s->iomem);

    /* Initialize the output IRQ lines used to manually trigger interrupts */
    for (uint64_t i = 0; i < ESP32S3_SYSTEM_CPU_INTR_COUNT; i++) {
        sysbus_init_irq(sbd, &s->irqs[i]);
    }
    qdev_init_gpio_out_named(DEVICE(s), s->gpspi_rst,
                             ESP32S3_CLOCK_GPSPI_RST_GPIO,
                             ESP32S3_GPSPI_RST_COUNT);
    qdev_init_gpio_out_named(DEVICE(sbd), &s->appcpu_stall_req,
                             ESP32S3_CLK_APPCPU_STALL_GPIO, 1);
    qdev_init_gpio_out_named(DEVICE(sbd), &s->appcpu_reset_req,
                             ESP32S3_CLK_APPCPU_RESET_GPIO, 1);
}

static void esp32s3_clock_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ESP32S3ClockClass* esp32s3_clock = ESP32S3_CLOCK_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = esp32s3_clock_reset_hold;
    dc->realize = esp32s3_clock_realize;

    esp32s3_clock->get_ext_dev_enc_dec_ctrl = esp32s3_clock_get_ext_dev_enc_dec_ctrl;
}

static const TypeInfo esp32s3_cache_info = {
    .name = TYPE_ESP32S3_CLOCK,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESP32S3ClockState),
    .instance_init = esp32s3_clock_init,
    .class_init = esp32s3_clock_class_init,
    .class_size = sizeof(ESP32S3ClockClass)
};

static void esp32s3_cache_register_types(void)
{
    type_register_static(&esp32s3_cache_info);
}

type_init(esp32s3_cache_register_types)

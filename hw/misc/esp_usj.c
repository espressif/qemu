/*
 * ESP32 USB Serial/JTAG controller emulation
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
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "hw/misc/esp_usj.h"

#define ESP_USJ_IN_EP_IDLE_STATE    1
#define ESP_USJ_TIMEOUT1_DEFAULT    0x00494100
#define ESP_USJ_P4_SRAM_DEFAULT     0x00001320
#define ESP_USJ_P4_DATE_DEFAULT     0x02112010
#define ESP_USJ_S31_DATE_DEFAULT    0x02412180

static void esp_usj_update_irq(ESPUsjState *s)
{
    uint32_t int_st = s->int_raw & s->int_ena;
    qemu_set_irq(s->irq, int_st != 0);
}

static void esp_usj_sof_start(ESPUsjState *s)
{
    if (qemu_chr_fe_backend_open(&s->chr) && !timer_pending(&s->sof_timer)) {
        timer_mod_ns(&s->sof_timer,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                     ESP_USJ_SOF_PERIOD_NS);
    }
}

static void esp_usj_sof_cb(void *opaque)
{
    ESPUsjState *s = ESP_USJ(opaque);

    if (!qemu_chr_fe_backend_open(&s->chr)) {
        return;
    }

    s->frame_num = (s->frame_num + 1) & R_ESP_USJ_FRAM_NUM_SOF_FRAME_INDEX_MASK;
    s->int_raw |= R_ESP_USJ_INT_RAW_SOF_MASK;
    esp_usj_update_irq(s);

    timer_mod_ns(&s->sof_timer,
                 qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + ESP_USJ_SOF_PERIOD_NS);
}

static void esp_usj_tx_flush(ESPUsjState *s)
{
    s->tx_cnt = 0;
    s->in_ep1_rd_addr = s->in_ep1_wr_addr;
    s->int_raw |= R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK;
    if (qemu_chr_fe_backend_open(&s->chr)) {
        s->int_raw |= R_ESP_USJ_INT_RAW_IN_TOKEN_REC_IN_EP1_MASK;
    }
    esp_usj_update_irq(s);
}

static int esp_usj_can_receive(void *opaque)
{
    ESPUsjState *s = ESP_USJ(opaque);
    return (int)fifo8_num_free(&s->rx_fifo);
}

static void esp_usj_receive(void *opaque, const uint8_t *buf, int size)
{
    ESPUsjState *s = ESP_USJ(opaque);
    uint32_t free_space = fifo8_num_free(&s->rx_fifo);
    uint32_t count = MIN((uint32_t)size, free_space);

    if (count == 0) {
        return;
    }

    fifo8_push_all(&s->rx_fifo, buf, count);
    s->out_ep1_wr_addr = (s->out_ep1_wr_addr + count) & 0x7f;
    s->int_raw |= R_ESP_USJ_INT_RAW_SERIAL_OUT_RECV_PKT_MASK;
    esp_usj_update_irq(s);
}

static void esp_usj_chr_event(void *opaque, QEMUChrEvent event)
{
    ESPUsjState *s = ESP_USJ(opaque);

    switch (event) {
    case CHR_EVENT_OPENED:
        esp_usj_sof_start(s);
        break;
    case CHR_EVENT_CLOSED:
        timer_del(&s->sof_timer);
        break;
    default:
        break;
    }
}

static uint64_t esp_usj_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESPUsjState *s = ESP_USJ(opaque);
    ESPUsjClass *uc = ESP_USJ_GET_CLASS(s);
    uint32_t r = 0;

    if (addr == uc->date_offset) {
        return s->date;
    }

    switch (addr) {
    case A_ESP_USJ_EP1:
        if (!fifo8_is_empty(&s->rx_fifo)) {
            r = fifo8_pop(&s->rx_fifo);
            s->out_ep1_rd_addr = (s->out_ep1_rd_addr + 1) & 0x7f;
            if (fifo8_is_empty(&s->rx_fifo)) {
                qemu_chr_fe_accept_input(&s->chr);
            }
        }
        break;

    case A_ESP_USJ_EP1_CONF:
        r = FIELD_DP32(0, ESP_USJ_EP1_CONF, SERIAL_IN_EP_DATA_FREE, 1);
        r = FIELD_DP32(r, ESP_USJ_EP1_CONF, SERIAL_OUT_EP_DATA_AVAIL,
                       !fifo8_is_empty(&s->rx_fifo) ? 1 : 0);
        break;

    case A_ESP_USJ_INT_RAW:
        r = s->int_raw;
        break;

    case A_ESP_USJ_INT_ST:
        r = s->int_raw & s->int_ena;
        break;

    case A_ESP_USJ_INT_ENA:
        r = s->int_ena;
        break;

    case A_ESP_USJ_INT_CLR:
        r = 0;
        break;

    case A_ESP_USJ_CONF0:
        r = s->conf0;
        break;

    case A_ESP_USJ_TEST:
        r = s->test;
        break;

    case A_ESP_USJ_JFIFO_ST:
        r = R_ESP_USJ_JFIFO_ST_IN_FIFO_EMPTY_MASK |
            R_ESP_USJ_JFIFO_ST_OUT_FIFO_EMPTY_MASK;
        break;

    case A_ESP_USJ_FRAM_NUM:
        r = FIELD_DP32(0, ESP_USJ_FRAM_NUM, SOF_FRAME_INDEX, s->frame_num);
        break;

    case A_ESP_USJ_IN_EP0_ST:
    case A_ESP_USJ_IN_EP2_ST:
    case A_ESP_USJ_IN_EP3_ST:
        r = ESP_USJ_IN_EP_IDLE_STATE;
        break;

    case A_ESP_USJ_IN_EP1_ST:
        r = FIELD_DP32(0, ESP_USJ_IN_EP1_ST, STATE, ESP_USJ_IN_EP_IDLE_STATE);
        r = FIELD_DP32(r, ESP_USJ_IN_EP1_ST, WR_ADDR, s->in_ep1_wr_addr);
        r = FIELD_DP32(r, ESP_USJ_IN_EP1_ST, RD_ADDR, s->in_ep1_rd_addr);
        break;

    case A_ESP_USJ_OUT_EP0_ST:
    case A_ESP_USJ_OUT_EP2_ST:
        r = 0;
        break;

    case A_ESP_USJ_OUT_EP1_ST:
        r = FIELD_DP32(0, ESP_USJ_OUT_EP1_ST, STATE, 0);
        r = FIELD_DP32(r, ESP_USJ_OUT_EP1_ST, WR_ADDR, s->out_ep1_wr_addr);
        r = FIELD_DP32(r, ESP_USJ_OUT_EP1_ST, RD_ADDR, s->out_ep1_rd_addr);
        r = FIELD_DP32(r, ESP_USJ_OUT_EP1_ST, REC_DATA_CNT,
                       fifo8_num_used(&s->rx_fifo));
        break;

    case A_ESP_USJ_MISC_CONF:
        r = s->misc_conf;
        break;

    case A_ESP_USJ_MEM_CONF:
        r = s->mem_conf;
        break;

    case A_ESP_USJ_CHIP_RST:
        if (uc->has_extended_regs) {
            r = s->chip_rst;
        }
        break;

    case A_ESP_USJ_SET_LINE_CODE_W0:
        if (uc->has_extended_regs) {
            r = s->set_line_code_w0;
        }
        break;

    case A_ESP_USJ_SET_LINE_CODE_W1:
        if (uc->has_extended_regs) {
            r = s->set_line_code_w1;
        }
        break;

    case A_ESP_USJ_GET_LINE_CODE_W0:
        if (uc->has_extended_regs) {
            r = s->get_line_code_w0;
        }
        break;

    case A_ESP_USJ_GET_LINE_CODE_W1:
        if (uc->has_extended_regs) {
            r = s->get_line_code_w1;
        }
        break;

    case A_ESP_USJ_CONFIG_UPDATE:
        r = 0;
        break;

    case A_ESP_USJ_SER_AFIFO_CONFIG:
        if (uc->has_extended_regs) {
            r = s->ser_afifo_config;
            r = FIELD_DP32(r, ESP_USJ_SER_AFIFO_CONFIG, OUT_REMPTY,
                           fifo8_is_empty(&s->rx_fifo) ? 1 : 0);
            r = FIELD_DP32(r, ESP_USJ_SER_AFIFO_CONFIG, IN_WFULL, 0);
        }
        break;

    case A_ESP_USJ_BUS_RESET_ST:
        if (uc->has_extended_regs) {
            r = R_ESP_USJ_BUS_RESET_ST_USB_BUS_RESET_ST_MASK;
        }
        break;

    case A_ESP_USJ_SERIAL_EP_TIMEOUT0:
        if (uc->has_p4_regs) {
            r = s->eco_low_48;
        } else if (uc->has_timeout_regs) {
            r = s->timeout0;
        }
        break;

    case A_ESP_USJ_SERIAL_EP_TIMEOUT1:
        if (uc->has_p4_regs) {
            r = s->eco_high_48;
        } else if (uc->has_timeout_regs) {
            r = s->timeout1;
        }
        break;

    case A_ESP_USJ_P4_ECO_CELL_CTRL_48:
        if (uc->has_p4_regs) {
            r = s->eco_cell_ctrl_48;
        }
        break;

    case A_ESP_USJ_P4_ECO_LOW_APB:
        if (uc->has_p4_regs) {
            r = s->eco_low_apb;
        }
        break;

    case A_ESP_USJ_P4_ECO_HIGH_APB:
        if (uc->has_p4_regs) {
            r = s->eco_high_apb;
        }
        break;

    case A_ESP_USJ_P4_ECO_CELL_CTRL_APB:
        if (uc->has_p4_regs) {
            r = s->eco_cell_ctrl_apb;
        }
        break;

    case A_ESP_USJ_P4_SRAM_CTRL:
        if (uc->has_p4_regs) {
            r = s->sram_ctrl;
        }
        break;

    default:
        break;
    }

    return r;
}

static void esp_usj_write(void *opaque, hwaddr addr, uint64_t value,
                          unsigned int size)
{
    ESPUsjState *s = ESP_USJ(opaque);
    ESPUsjClass *uc = ESP_USJ_GET_CLASS(s);
    uint32_t val = (uint32_t)value;

    if (addr == uc->date_offset) {
        s->date = val;
        return;
    }

    switch (addr) {
    case A_ESP_USJ_EP1: {
        uint8_t ch = val & 0xff;
        if (qemu_chr_fe_backend_open(&s->chr)) {
            qemu_chr_fe_write_all(&s->chr, &ch, 1);
        }
        s->in_ep1_wr_addr = (s->in_ep1_wr_addr + 1) & 0x7f;
        s->tx_cnt++;
        if (s->tx_cnt >= ESP_USJ_FIFO_SIZE) {
            esp_usj_tx_flush(s);
        }
        break;
    }

    case A_ESP_USJ_EP1_CONF:
        if (val & R_ESP_USJ_EP1_CONF_WR_DONE_MASK) {
            esp_usj_tx_flush(s);
        }
        break;

    case A_ESP_USJ_INT_ENA:
        s->int_ena = val & ESP_USJ_INTR_MASK;
        esp_usj_update_irq(s);
        break;

    case A_ESP_USJ_INT_CLR:
        s->int_raw &= ~val;
        esp_usj_update_irq(s);
        break;

    case A_ESP_USJ_CONF0:
        s->conf0 = val;
        break;

    case A_ESP_USJ_TEST:
        s->test = (s->test & (R_ESP_USJ_TEST_RX_RCV_MASK |
                              R_ESP_USJ_TEST_RX_DP_MASK)) |
                  (val & ~(R_ESP_USJ_TEST_RX_RCV_MASK |
                           R_ESP_USJ_TEST_RX_DP_MASK));
        break;

    case A_ESP_USJ_MISC_CONF:
        s->misc_conf = val;
        break;

    case A_ESP_USJ_MEM_CONF:
        s->mem_conf = val;
        break;

    case A_ESP_USJ_CHIP_RST:
        if (uc->has_extended_regs) {
            s->chip_rst = val & R_ESP_USJ_CHIP_RST_USB_UART_CHIP_RST_DIS_MASK;
        }
        break;

    case A_ESP_USJ_GET_LINE_CODE_W0:
        if (uc->has_extended_regs) {
            s->get_line_code_w0 = val;
        }
        break;

    case A_ESP_USJ_GET_LINE_CODE_W1:
        if (uc->has_extended_regs) {
            s->get_line_code_w1 = val;
        }
        break;

    case A_ESP_USJ_SER_AFIFO_CONFIG:
        if (uc->has_extended_regs) {
            s->ser_afifo_config = val & 0x0f;
            if (val & (R_ESP_USJ_SER_AFIFO_CONFIG_IN_RESET_WR_MASK |
                       R_ESP_USJ_SER_AFIFO_CONFIG_IN_RESET_RD_MASK)) {
                s->tx_cnt = 0;
                s->in_ep1_wr_addr = 0;
                s->in_ep1_rd_addr = 0;
            }
            if (val & (R_ESP_USJ_SER_AFIFO_CONFIG_OUT_RESET_WR_MASK |
                       R_ESP_USJ_SER_AFIFO_CONFIG_OUT_RESET_RD_MASK)) {
                fifo8_reset(&s->rx_fifo);
                s->out_ep1_wr_addr = 0;
                s->out_ep1_rd_addr = 0;
                qemu_chr_fe_accept_input(&s->chr);
            }
        }
        break;

    case A_ESP_USJ_SERIAL_EP_TIMEOUT0:
        if (uc->has_p4_regs) {
            s->eco_low_48 = val;
        } else if (uc->has_timeout_regs) {
            s->timeout0 = val;
        }
        break;

    case A_ESP_USJ_SERIAL_EP_TIMEOUT1:
        if (uc->has_p4_regs) {
            s->eco_high_48 = val;
        } else if (uc->has_timeout_regs) {
            s->timeout1 = val;
        }
        break;

    case A_ESP_USJ_P4_ECO_CELL_CTRL_48:
        if (uc->has_p4_regs) {
            s->eco_cell_ctrl_48 = val;
        }
        break;

    case A_ESP_USJ_P4_ECO_LOW_APB:
        if (uc->has_p4_regs) {
            s->eco_low_apb = val;
        }
        break;

    case A_ESP_USJ_P4_ECO_HIGH_APB:
        if (uc->has_p4_regs) {
            s->eco_high_apb = val;
        }
        break;

    case A_ESP_USJ_P4_ECO_CELL_CTRL_APB:
        if (uc->has_p4_regs) {
            s->eco_cell_ctrl_apb = val;
        }
        break;

    case A_ESP_USJ_P4_SRAM_CTRL:
        if (uc->has_p4_regs) {
            s->sram_ctrl = val;
        }
        break;

    default:
        break;
    }
}

static const MemoryRegionOps esp_usj_ops = {
    .read = esp_usj_read,
    .write = esp_usj_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void esp_usj_reset_hold(Object *obj, ResetType type)
{
    ESPUsjState *s = ESP_USJ(obj);
    ESPUsjClass *uc = ESP_USJ_GET_CLASS(s);

    timer_del(&s->sof_timer);
    fifo8_reset(&s->rx_fifo);

    s->int_raw = R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK;
    s->int_ena = 0;
    s->conf0 = R_ESP_USJ_CONF0_DP_PULLUP_MASK |
               R_ESP_USJ_CONF0_USB_PAD_ENABLE_MASK;
    s->test = R_ESP_USJ_TEST_RX_RCV_MASK | R_ESP_USJ_TEST_RX_DP_MASK;
    s->misc_conf = 0;
    s->mem_conf = R_ESP_USJ_MEM_CONF_USB_MEM_CLK_EN_MASK;
    s->chip_rst = 0;
    s->set_line_code_w0 = 0;
    s->set_line_code_w1 = 0;
    s->get_line_code_w0 = 0;
    s->get_line_code_w1 = 0;
    s->ser_afifo_config = 0;
    s->timeout0 = 0;
    s->timeout1 = ESP_USJ_TIMEOUT1_DEFAULT;
    s->eco_low_48 = 0;
    s->eco_high_48 = UINT32_MAX;
    s->eco_cell_ctrl_48 = 0;
    s->eco_low_apb = 0;
    s->eco_high_apb = UINT32_MAX;
    s->eco_cell_ctrl_apb = 0;
    s->sram_ctrl = ESP_USJ_P4_SRAM_DEFAULT;
    s->date = uc->date_value;

    s->frame_num = 0;
    s->tx_cnt = 0;
    s->in_ep1_wr_addr = 0;
    s->in_ep1_rd_addr = 0;
    s->out_ep1_wr_addr = 0;
    s->out_ep1_rd_addr = 0;

    qemu_irq_lower(s->irq);
    esp_usj_sof_start(s);
}

static void esp_usj_realize(DeviceState *dev, Error **errp)
{
    ESPUsjState *s = ESP_USJ(dev);

    qemu_chr_fe_set_handlers(&s->chr, esp_usj_can_receive, esp_usj_receive,
                             esp_usj_chr_event, NULL, s, NULL, true);
}

static void esp_usj_init(Object *obj)
{
    ESPUsjState *s = ESP_USJ(obj);
    ESPUsjClass *uc = ESP_USJ_GET_CLASS(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp_usj_ops, s,
                          TYPE_ESP_USJ, uc->regs_size);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
    fifo8_create(&s->rx_fifo, ESP_USJ_FIFO_SIZE);
    timer_init_ns(&s->sof_timer, QEMU_CLOCK_VIRTUAL, esp_usj_sof_cb, s);
}

static void esp_usj_finalize(Object *obj)
{
    ESPUsjState *s = ESP_USJ(obj);

    timer_del(&s->sof_timer);
    fifo8_destroy(&s->rx_fifo);
}

static Property esp_usj_properties[] = {
    DEFINE_PROP_CHR("chardev", ESPUsjState, chr),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp_usj_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    ESPUsjClass *uc = ESP_USJ_CLASS(klass);

    uc->regs_size = ESP_USJ_REGS_SIZE;
    uc->date_offset = A_ESP_USJ_DATE;
    uc->date_value = 0x02007300;
    uc->has_extended_regs = false;
    uc->has_timeout_regs = false;
    uc->has_p4_regs = false;

    rc->phases.hold = esp_usj_reset_hold;
    dc->realize = esp_usj_realize;
    device_class_set_props(dc, esp_usj_properties);
}

static void esp32p4_jtag_class_init(ObjectClass *klass, void *data)
{
    ESPUsjClass *uc = ESP_USJ_CLASS(klass);

    uc->regs_size = ESP_USJ_P4_REGS_SIZE;
    uc->date_offset = A_ESP_USJ_P4_DATE;
    uc->date_value = ESP_USJ_P4_DATE_DEFAULT;
    uc->has_extended_regs = true;
    uc->has_p4_regs = true;
}

static void esp32s31_jtag_class_init(ObjectClass *klass, void *data)
{
    ESPUsjClass *uc = ESP_USJ_CLASS(klass);

    uc->date_value = ESP_USJ_S31_DATE_DEFAULT;
    uc->has_extended_regs = true;
    uc->has_timeout_regs = true;
}

static const TypeInfo esp_usj_types[] = {
    {
        .name = TYPE_ESP_USJ,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(ESPUsjState),
        .instance_init = esp_usj_init,
        .instance_finalize = esp_usj_finalize,
        .class_size = sizeof(ESPUsjClass),
        .class_init = esp_usj_class_init,
    },
    {
        .name = TYPE_ESP32P4_JTAG,
        .parent = TYPE_ESP_USJ,
        .class_init = esp32p4_jtag_class_init,
    },
    {
        .name = TYPE_ESP32S31_JTAG,
        .parent = TYPE_ESP_USJ,
        .class_init = esp32s31_jtag_class_init,
    },
};

DEFINE_TYPES(esp_usj_types)

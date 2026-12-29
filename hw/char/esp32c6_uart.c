/*
 * ESP32-C6 UART emulation
 *
 * Shared base for chips with the C6 register layout: 8-bit FIFO thresholds in
 * CONF1, RX timeout moved to TOUT_CONF at 0x64, AUTOBAUD_EN at bit 19 and
 * RXFIFO_RST at bit 22 of CONF0_SYNC, RXD_CNT at 0x84, and a 4-byte APB RX
 * AFIFO in front of the 128-byte RX SRAM.
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/char/esp32c6_uart.h"

#define ESP32C6_UART_AUTOBAUD_BAUD 115200
#define ESP32C6_UART_PULSE_IDLE    0xfff

static uint64_t esp32c6_uart_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESP32C6UARTClass *class = ESP32C6_UART_GET_CLASS(opaque);
    ESP32C6UARTState *s = ESP32C6_UART(opaque);

    switch (addr) {
    case A_ESP32C6_UART_RX_FILT:
        return s->rx_filt;

    case A_ESP32C6_UART_CONF1:
        return s->conf1;

    case A_ESP32C6_UART_HWFC_CONF:
        return s->hwfc_conf;

    case A_ESP32C6_UART_SLEEP_CONF0:
        return s->sleep_conf0;

    case A_ESP32C6_UART_MEM_CONF:
        return s->mem_conf;

    case A_ESP32C6_UART_TOUT_CONF:
        return s->tout_conf;

    case A_ESP32C6_UART_MEM_RX_STATUS: {
        uint32_t r = FIELD_DP32(0, ESP32C6_UART_MEM_RX_STATUS, RX_SRAM_RADDR,
                                UART_FIFO_LENGTH + s->parent.rx_rd);
        return FIELD_DP32(r, ESP32C6_UART_MEM_RX_STATUS, RX_SRAM_WADDR,
                          UART_FIFO_LENGTH + s->parent.rx_wr);
    }

    case A_ESP32C6_UART_LOWPULSE:
    case A_ESP32C6_UART_HIGHPULSE:
        if (s->parent.reg[R_UART_RXD_CNT]) {
            uint32_t sclk = ESP32_UART_GET_CLASS(s)->sclk_freq;
            return (sclk + ESP32C6_UART_AUTOBAUD_BAUD / 2) /
                   ESP32C6_UART_AUTOBAUD_BAUD - 1;
        }
        return ESP32C6_UART_PULSE_IDLE;

    case A_ESP32C6_UART_RXD_CNT:
        return s->parent.reg[R_UART_RXD_CNT];

    case A_ESP32C6_UART_CLK_CONF:
        return s->clk_conf;

    case A_ESP32C6_UART_AFIFO_STATUS: {
        uint32_t r = 0;
        r = FIELD_DP32(r, ESP32C6_UART_AFIFO_STATUS, TX_AFIFO_FULL,
                       fifo8_is_full(&s->parent.tx_fifo));
        r = FIELD_DP32(r, ESP32C6_UART_AFIFO_STATUS, TX_AFIFO_EMPTY,
                       fifo8_is_empty(&s->parent.tx_fifo));
        r = FIELD_DP32(r, ESP32C6_UART_AFIFO_STATUS, RX_AFIFO_FULL,
                       s->parent.rx_afifo_cnt == ESP32C6_UART_RX_AFIFO_LEN);
        r = FIELD_DP32(r, ESP32C6_UART_AFIFO_STATUS, RX_AFIFO_EMPTY,
                       s->parent.rx_afifo_cnt == 0);
        return r;
    }

    case A_ESP32C6_UART_REG_UPDATE:
        return 0;

    default:
        if (addr >= UART_REG_CNT * sizeof(uint32_t)) {
            return 0;
        }
        return class->parent_uart_read(opaque, addr, size);
    }
}

static void esp32c6_uart_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned int size)
{
    ESP32C6UARTClass *class = ESP32C6_UART_GET_CLASS(opaque);
    ESP32C6UARTState *s = ESP32C6_UART(opaque);
    ESP32UARTState *base = &s->parent;

    switch (addr) {
    case A_ESP32C6_UART_RX_FILT:
        s->rx_filt = value;
        break;

    case A_ESP32C6_UART_CONF0_SYNC:
        class->parent_uart_write(opaque, A_UART_AUTOBAUD,
                                 FIELD_EX32(value, ESP32C6_UART_CONF0_SYNC,
                                            AUTOBAUD_EN),
                                 sizeof(uint32_t));
        class->parent_uart_write(opaque, addr, value, size);
        break;

    case A_ESP32C6_UART_CONF1:
        s->conf1 = value;
        base->tx_empty_threshold =
            FIELD_EX32(value, ESP32C6_UART_CONF1, TXFIFO_EMPTY_THRHD);
        base->rx_full_threshold =
            FIELD_EX32(value, ESP32C6_UART_CONF1, RXFIFO_FULL_THRHD);
        esp32_uart_update_irq(base);
        break;

    case A_ESP32C6_UART_HWFC_CONF:
        s->hwfc_conf = value;
        break;

    case A_ESP32C6_UART_SLEEP_CONF0:
        s->sleep_conf0 = value;
        break;

    case A_ESP32C6_UART_MEM_CONF:
        s->mem_conf = value;
        break;

    case A_ESP32C6_UART_TOUT_CONF:
        s->tout_conf = value;
        base->rx_tout_ena =
            FIELD_EX32(value, ESP32C6_UART_TOUT_CONF, RX_TOUT_EN) != 0;
        base->rx_tout_thres =
            FIELD_EX32(value, ESP32C6_UART_TOUT_CONF, RX_TOUT_THRHD);
        esp32_uart_set_rx_timeout(base);
        esp32_uart_update_irq(base);
        break;

    case A_ESP32C6_UART_CLK_CONF:
        s->clk_conf = value;
        break;

    case A_ESP32C6_UART_REG_UPDATE:
        break;

    default:
        if (addr >= UART_REG_CNT * sizeof(uint32_t)) {
            return;
        }
        class->parent_uart_write(opaque, addr, value, size);
        break;
    }
}

static void esp32c6_uart_reset_hold(Object *obj, ResetType type)
{
    ESP32C6UARTClass *class = ESP32C6_UART_GET_CLASS(obj);
    ESP32C6UARTState *s = ESP32C6_UART(obj);

    if (class->parent_phases.hold) {
        class->parent_phases.hold(obj, type);
    }

    s->conf1 = FIELD_DP32(0, ESP32C6_UART_CONF1, RXFIFO_FULL_THRHD,
                          UART_RXFIFO_FULL_THRHD_DEFAULT);
    s->conf1 = FIELD_DP32(s->conf1, ESP32C6_UART_CONF1, TXFIFO_EMPTY_THRHD,
                          UART_TXFIFO_EMPTY_THRHD_DEFAULT);
    s->tout_conf = FIELD_DP32(0, ESP32C6_UART_TOUT_CONF, RX_TOUT_THRHD,
                              ESP32C6_UART_TOUT_THRHD_DEFAULT);
    s->parent.rx_tout_thres = ESP32C6_UART_TOUT_THRHD_DEFAULT;
    s->mem_conf = 0;
    s->rx_filt = 0;
    s->hwfc_conf = 0;
    s->sleep_conf0 = 0;
    s->clk_conf = ESP32C6_UART_CLK_CONF_DEFAULT;
}

static void esp32c6_uart_init(Object *obj)
{
    ESP32UARTState *s = ESP32_UART(obj);

    memory_region_set_size(&s->iomem, ESP32C6_UART_IO_SIZE);
}

static void esp32c6_uart_class_init(ObjectClass *klass, void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    ESP32C6UARTClass *c6 = ESP32C6_UART_CLASS(klass);
    ESP32UARTClass *esp32 = ESP32_UART_CLASS(klass);

    esp32->rxfifo_rst_mask = R_ESP32C6_UART_CONF0_SYNC_RXFIFO_RST_MASK;
    esp32->rx_afifo_len = ESP32C6_UART_RX_AFIFO_LEN;

    resettable_class_set_parent_phases(rc, NULL, esp32c6_uart_reset_hold, NULL,
                                       &c6->parent_phases);

    c6->parent_uart_write = esp32->uart_write;
    c6->parent_uart_read = esp32->uart_read;
    esp32->uart_write = esp32c6_uart_write;
    esp32->uart_read = esp32c6_uart_read;
}

static const TypeInfo esp32c6_uart_info = {
    .name = TYPE_ESP32C6_UART,
    .parent = TYPE_ESP32_UART,
    .instance_size = sizeof(ESP32C6UARTState),
    .instance_init = esp32c6_uart_init,
    .class_init = esp32c6_uart_class_init,
    .class_size = sizeof(ESP32C6UARTClass),
};

static void esp32c6_uart_register_types(void)
{
    type_register_static(&esp32c6_uart_info);
}

type_init(esp32c6_uart_register_types)

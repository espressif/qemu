/*
 * ESP32-C6 UART (and shared base for chips using the C6 register layout:
 * ESP32-C6, ESP32-H2, ESP32-C5, ESP32-C61, ESP32-H4, ESP32-P4, ESP32-S31)
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "esp32_uart.h"

#define TYPE_ESP32C6_UART "esp32c6_soc.uart"
#define ESP32C6_UART(obj)           OBJECT_CHECK(ESP32C6UARTState, (obj), TYPE_ESP32C6_UART)
#define ESP32C6_UART_GET_CLASS(obj) OBJECT_GET_CLASS(ESP32C6UARTClass, obj, TYPE_ESP32C6_UART)
#define ESP32C6_UART_CLASS(klass)   OBJECT_CLASS_CHECK(ESP32C6UARTClass, klass, TYPE_ESP32C6_UART)

#define ESP32C6_UART_IO_SIZE 0x100
#define ESP32C6_UART_RX_AFIFO_LEN 4
#define ESP32C6_UART_TOUT_THRHD_DEFAULT 10
#define ESP32C6_UART_CLK_CONF_DEFAULT 0x03000000

typedef struct ESP32C6UARTState {
    ESP32UARTState parent;

    uint32_t conf1;
    uint32_t tout_conf;
    uint32_t mem_conf;
    uint32_t rx_filt;
    uint32_t hwfc_conf;
    uint32_t sleep_conf0;
    uint32_t clk_conf;
} ESP32C6UARTState;

typedef struct ESP32C6UARTClass {
    ESP32UARTClass parent_class;

    ResettablePhases parent_phases;
    void (*parent_uart_write)(void *opaque, hwaddr addr, uint64_t value, unsigned int size);
    uint64_t (*parent_uart_read)(void *opaque, hwaddr addr, unsigned int size);
} ESP32C6UARTClass;

REG32(ESP32C6_UART_RX_FILT, 0x18)
REG32(ESP32C6_UART_CONF0_SYNC, 0x20)
    FIELD(ESP32C6_UART_CONF0_SYNC, AUTOBAUD_EN, 19, 1)
    FIELD(ESP32C6_UART_CONF0_SYNC, RXFIFO_RST, 22, 1)
REG32(ESP32C6_UART_CONF1, 0x24)
    FIELD(ESP32C6_UART_CONF1, RXFIFO_FULL_THRHD, 0, 8)
    FIELD(ESP32C6_UART_CONF1, TXFIFO_EMPTY_THRHD, 8, 8)
REG32(ESP32C6_UART_HWFC_CONF, 0x2c)
REG32(ESP32C6_UART_SLEEP_CONF0, 0x30)
REG32(ESP32C6_UART_MEM_CONF, 0x60)
REG32(ESP32C6_UART_TOUT_CONF, 0x64)
    FIELD(ESP32C6_UART_TOUT_CONF, RX_TOUT_EN, 0, 1)
    FIELD(ESP32C6_UART_TOUT_CONF, RX_TOUT_FLOW_DIS, 1, 1)
    FIELD(ESP32C6_UART_TOUT_CONF, RX_TOUT_THRHD, 2, 10)
REG32(ESP32C6_UART_MEM_RX_STATUS, 0x6c)
    FIELD(ESP32C6_UART_MEM_RX_STATUS, RX_SRAM_RADDR, 0, 8)
    FIELD(ESP32C6_UART_MEM_RX_STATUS, RX_SRAM_WADDR, 9, 8)
REG32(ESP32C6_UART_LOWPULSE, 0x7c)
REG32(ESP32C6_UART_HIGHPULSE, 0x80)
REG32(ESP32C6_UART_RXD_CNT, 0x84)
REG32(ESP32C6_UART_CLK_CONF, 0x88)
REG32(ESP32C6_UART_DATE, 0x8c)
REG32(ESP32C6_UART_AFIFO_STATUS, 0x90)
    FIELD(ESP32C6_UART_AFIFO_STATUS, TX_AFIFO_FULL, 0, 1)
    FIELD(ESP32C6_UART_AFIFO_STATUS, TX_AFIFO_EMPTY, 1, 1)
    FIELD(ESP32C6_UART_AFIFO_STATUS, RX_AFIFO_FULL, 2, 1)
    FIELD(ESP32C6_UART_AFIFO_STATUS, RX_AFIFO_EMPTY, 3, 1)
REG32(ESP32C6_UART_REG_UPDATE, 0x98)
REG32(ESP32C6_UART_ID, 0x9c)

/*
 * ESP32 USB Serial/JTAG controller emulation
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/hw.h"
#include "hw/sysbus.h"
#include "hw/registerfields.h"
#include "chardev/char-fe.h"
#include "qemu/fifo8.h"
#include "qemu/timer.h"

#define TYPE_ESP_USJ "misc.esp.usb_serial_jtag"
#define ESP_USJ(obj) \
    OBJECT_CHECK(ESPUsjState, (obj), TYPE_ESP_USJ)
#define ESP_USJ_CLASS(klass) \
    OBJECT_CLASS_CHECK(ESPUsjClass, (klass), TYPE_ESP_USJ)
#define ESP_USJ_GET_CLASS(obj) \
    OBJECT_GET_CLASS(ESPUsjClass, (obj), TYPE_ESP_USJ)

#define TYPE_ESP32P4_JTAG "misc.esp32p4.usb_serial_jtag"
#define TYPE_ESP32S31_JTAG "misc.esp32s31.usb_serial_jtag"

#define ESP_USJ_REGS_SIZE       0x84
#define ESP_USJ_P4_REGS_SIZE    0x8c
#define ESP_USJ_FIFO_SIZE       64
#define ESP_USJ_SOF_PERIOD_NS   (1 * SCALE_MS)
#define ESP_USJ_INTR_MASK       0x7ffff

REG32(ESP_USJ_EP1, 0x00)
    FIELD(ESP_USJ_EP1, RDWR_BYTE, 0, 8)

REG32(ESP_USJ_EP1_CONF, 0x04)
    FIELD(ESP_USJ_EP1_CONF, WR_DONE, 0, 1)
    FIELD(ESP_USJ_EP1_CONF, SERIAL_IN_EP_DATA_FREE, 1, 1)
    FIELD(ESP_USJ_EP1_CONF, SERIAL_OUT_EP_DATA_AVAIL, 2, 1)

REG32(ESP_USJ_INT_RAW, 0x08)
    FIELD(ESP_USJ_INT_RAW, JTAG_IN_FLUSH, 0, 1)
    FIELD(ESP_USJ_INT_RAW, SOF, 1, 1)
    FIELD(ESP_USJ_INT_RAW, SERIAL_OUT_RECV_PKT, 2, 1)
    FIELD(ESP_USJ_INT_RAW, SERIAL_IN_EMPTY, 3, 1)
    FIELD(ESP_USJ_INT_RAW, PID_ERR, 4, 1)
    FIELD(ESP_USJ_INT_RAW, CRC5_ERR, 5, 1)
    FIELD(ESP_USJ_INT_RAW, CRC16_ERR, 6, 1)
    FIELD(ESP_USJ_INT_RAW, STUFF_ERR, 7, 1)
    FIELD(ESP_USJ_INT_RAW, IN_TOKEN_REC_IN_EP1, 8, 1)
    FIELD(ESP_USJ_INT_RAW, USB_BUS_RESET, 9, 1)
    FIELD(ESP_USJ_INT_RAW, OUT_EP1_ZERO_PAYLOAD, 10, 1)
    FIELD(ESP_USJ_INT_RAW, OUT_EP2_ZERO_PAYLOAD, 11, 1)

REG32(ESP_USJ_INT_ST, 0x0c)
REG32(ESP_USJ_INT_ENA, 0x10)
REG32(ESP_USJ_INT_CLR, 0x14)

REG32(ESP_USJ_CONF0, 0x18)
    FIELD(ESP_USJ_CONF0, DP_PULLUP, 9, 1)
    FIELD(ESP_USJ_CONF0, USB_PAD_ENABLE, 14, 1)

REG32(ESP_USJ_TEST, 0x1c)
    FIELD(ESP_USJ_TEST, RX_RCV, 4, 1)
    FIELD(ESP_USJ_TEST, RX_DP, 5, 1)

REG32(ESP_USJ_JFIFO_ST, 0x20)
    FIELD(ESP_USJ_JFIFO_ST, IN_FIFO_EMPTY, 2, 1)
    FIELD(ESP_USJ_JFIFO_ST, OUT_FIFO_EMPTY, 6, 1)

REG32(ESP_USJ_FRAM_NUM, 0x24)
    FIELD(ESP_USJ_FRAM_NUM, SOF_FRAME_INDEX, 0, 11)

REG32(ESP_USJ_IN_EP0_ST, 0x28)
REG32(ESP_USJ_IN_EP1_ST, 0x2c)
    FIELD(ESP_USJ_IN_EP1_ST, STATE, 0, 2)
    FIELD(ESP_USJ_IN_EP1_ST, WR_ADDR, 2, 7)
    FIELD(ESP_USJ_IN_EP1_ST, RD_ADDR, 9, 7)

REG32(ESP_USJ_IN_EP2_ST, 0x30)
REG32(ESP_USJ_IN_EP3_ST, 0x34)
REG32(ESP_USJ_OUT_EP0_ST, 0x38)

REG32(ESP_USJ_OUT_EP1_ST, 0x3c)
    FIELD(ESP_USJ_OUT_EP1_ST, STATE, 0, 2)
    FIELD(ESP_USJ_OUT_EP1_ST, WR_ADDR, 2, 7)
    FIELD(ESP_USJ_OUT_EP1_ST, RD_ADDR, 9, 7)
    FIELD(ESP_USJ_OUT_EP1_ST, REC_DATA_CNT, 16, 7)

REG32(ESP_USJ_OUT_EP2_ST, 0x40)
REG32(ESP_USJ_MISC_CONF, 0x44)

REG32(ESP_USJ_MEM_CONF, 0x48)
    FIELD(ESP_USJ_MEM_CONF, USB_MEM_PD, 0, 1)
    FIELD(ESP_USJ_MEM_CONF, USB_MEM_CLK_EN, 1, 1)

/* Extended registers present on ESP32-C6 / H2 / C5 / C61 / H4 / P4 / S31 */
REG32(ESP_USJ_CHIP_RST, 0x4c)
    FIELD(ESP_USJ_CHIP_RST, RTS, 0, 1)
    FIELD(ESP_USJ_CHIP_RST, DTR, 1, 1)
    FIELD(ESP_USJ_CHIP_RST, USB_UART_CHIP_RST_DIS, 2, 1)

REG32(ESP_USJ_SET_LINE_CODE_W0, 0x50)
REG32(ESP_USJ_SET_LINE_CODE_W1, 0x54)
REG32(ESP_USJ_GET_LINE_CODE_W0, 0x58)
REG32(ESP_USJ_GET_LINE_CODE_W1, 0x5c)
REG32(ESP_USJ_CONFIG_UPDATE, 0x60)

REG32(ESP_USJ_SER_AFIFO_CONFIG, 0x64)
    FIELD(ESP_USJ_SER_AFIFO_CONFIG, IN_RESET_WR, 0, 1)
    FIELD(ESP_USJ_SER_AFIFO_CONFIG, IN_RESET_RD, 1, 1)
    FIELD(ESP_USJ_SER_AFIFO_CONFIG, OUT_RESET_WR, 2, 1)
    FIELD(ESP_USJ_SER_AFIFO_CONFIG, OUT_RESET_RD, 3, 1)
    FIELD(ESP_USJ_SER_AFIFO_CONFIG, OUT_REMPTY, 4, 1)
    FIELD(ESP_USJ_SER_AFIFO_CONFIG, IN_WFULL, 5, 1)

REG32(ESP_USJ_BUS_RESET_ST, 0x68)
    FIELD(ESP_USJ_BUS_RESET_ST, USB_BUS_RESET_ST, 0, 1)

/* Timeout registers on ESP32-C5 / C61 / H4 / S31 */
REG32(ESP_USJ_SERIAL_EP_TIMEOUT0, 0x6c)
REG32(ESP_USJ_SERIAL_EP_TIMEOUT1, 0x70)

/* ECO and SRAM registers on ESP32-P4 */
REG32(ESP_USJ_P4_ECO_LOW_48, 0x6c)
REG32(ESP_USJ_P4_ECO_HIGH_48, 0x70)
REG32(ESP_USJ_P4_ECO_CELL_CTRL_48, 0x74)
REG32(ESP_USJ_P4_ECO_LOW_APB, 0x78)
REG32(ESP_USJ_P4_ECO_HIGH_APB, 0x7c)
REG32(ESP_USJ_P4_ECO_CELL_CTRL_APB, 0x80)
REG32(ESP_USJ_P4_SRAM_CTRL, 0x84)
REG32(ESP_USJ_P4_DATE, 0x88)

REG32(ESP_USJ_DATE, 0x80)

typedef struct ESPUsjState {
    SysBusDevice parent_object;
    MemoryRegion iomem;
    qemu_irq irq;
    CharBackend chr;

    QEMUTimer sof_timer;
    Fifo8 rx_fifo;

    uint32_t int_raw;
    uint32_t int_ena;
    uint32_t conf0;
    uint32_t test;
    uint32_t misc_conf;
    uint32_t mem_conf;
    uint32_t chip_rst;
    uint32_t set_line_code_w0;
    uint32_t set_line_code_w1;
    uint32_t get_line_code_w0;
    uint32_t get_line_code_w1;
    uint32_t ser_afifo_config;
    uint32_t timeout0;
    uint32_t timeout1;
    uint32_t eco_low_48;
    uint32_t eco_high_48;
    uint32_t eco_cell_ctrl_48;
    uint32_t eco_low_apb;
    uint32_t eco_high_apb;
    uint32_t eco_cell_ctrl_apb;
    uint32_t sram_ctrl;
    uint32_t date;

    uint16_t frame_num;
    uint8_t tx_cnt;
    uint8_t in_ep1_wr_addr;
    uint8_t in_ep1_rd_addr;
    uint8_t out_ep1_wr_addr;
    uint8_t out_ep1_rd_addr;
} ESPUsjState;

typedef struct ESPUsjClass {
    SysBusDeviceClass parent_class;

    hwaddr regs_size;
    hwaddr date_offset;
    uint32_t date_value;
    bool has_extended_regs;
    bool has_timeout_regs;
    bool has_p4_regs;
} ESPUsjClass;

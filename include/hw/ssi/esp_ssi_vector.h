/*
 * Espressif vectored/bulk SSI peripheral interface
 *
 * Allows SSIPeripheral devices attached to a standard QEMU SSIBus (such as
 * QSPI displays copying guest DMA buffers into a host framebuffer) to opt into
 * phase-aware, scatter-gather transfers without modifying upstream SSIBus.
 * Peripherals that do not implement this interface (or return false from
 * transfer_vec) transparently fall back to byte-wise ssi_transfer().
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "qemu/iov.h"
#include "qom/object.h"
#include "hw/ssi/ssi.h"

#define TYPE_ESP_SSI_VECTOR "esp-ssi-vector"

typedef struct EspSsiVectorClass EspSsiVectorClass;
DECLARE_CLASS_CHECKERS(EspSsiVectorClass, ESP_SSI_VECTOR, TYPE_ESP_SSI_VECTOR)
#define ESP_SSI_VECTOR(obj) \
    INTERFACE_CHECK(EspSsiVector, (obj), TYPE_ESP_SSI_VECTOR)

typedef struct EspSsiVector EspSsiVector;

/*
 * Complete SPI transaction (or one continuation segment under CS_KEEP_ACTIVE).
 *
 * Command and address bytes are provided in on-wire byte order. For data
 * phases backed by GDMA, tx_iov and rx_iov point directly into mapped guest
 * RAM when possible so peripherals can copy directly with iov_to_buf() or
 * iov_from_buf().
 *
 * Invariants guaranteed by esp_ssi_transfer():
 * - When tx_lines > 0 and data_bits > 0, iov_size(tx_iov, tx_iov_cnt) equals
 *   (data_bits + 7) / 8.
 * - When rx_lines > 0 and data_bits > 0, iov_size(rx_iov, rx_iov_cnt) equals
 *   (data_bits + 7) / 8.
 */
typedef struct EspSsiTransfer {
    uint8_t cmd[2];
    uint8_t cmd_bits;
    uint8_t cmd_lines;

    uint8_t addr[4];
    uint8_t addr_bits;
    uint8_t addr_lines;

    uint16_t dummy_cycles;
    uint8_t dummy_lines;

    uint32_t data_bits;
    uint8_t tx_lines;
    uint8_t rx_lines;
    bool full_duplex;
    uint8_t idle_mosi;

    const struct iovec *tx_iov;
    unsigned int tx_iov_cnt;
    const struct iovec *rx_iov;
    unsigned int rx_iov_cnt;
} EspSsiTransfer;

struct EspSsiVectorClass {
    InterfaceClass parent;

    /*
     * Handle a vectored SPI transaction. Return true if handled, or false to
     * fall back to byte-wise ssi_transfer().
     */
    bool (*transfer_vec)(EspSsiVector *dev, const EspSsiTransfer *xfer);
};

static inline uint32_t esp_ssi_transfer_data_bytes(const EspSsiTransfer *xfer)
{
    return (xfer->data_bits + 7) / 8;
}

static inline uint16_t esp_ssi_transfer_cmd_val(const EspSsiTransfer *xfer)
{
    if (xfer->cmd_bits == 0) {
        return 0;
    }
    if (xfer->cmd_bits <= 8) {
        return xfer->cmd[0];
    }
    return ((uint16_t)xfer->cmd[0] << 8) | xfer->cmd[1];
}

static inline uint32_t esp_ssi_transfer_addr_val(const EspSsiTransfer *xfer)
{
    const uint32_t n = (xfer->addr_bits + 7) / 8;
    uint32_t val = 0;

    for (uint32_t i = 0; i < n && i < 4; i++) {
        val = (val << 8) | xfer->addr[i];
    }
    return val;
}

/*
 * Dispatch @xfer to selected peripheral(s) on @bus.
 *
 * Uses EspSsiVectorClass::transfer_vec() when all selected peripherals on @bus
 * implement TYPE_ESP_SSI_VECTOR and accept the transfer; otherwise falls back
 * to byte-wise ssi_transfer() across all phases.
 */
void esp_ssi_transfer(SSIBus *bus, const EspSsiTransfer *xfer);

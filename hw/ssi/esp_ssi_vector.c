/*
 * Espressif vectored/bulk SSI peripheral interface
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/module.h"
#include "hw/ssi/esp_ssi_vector.h"

static bool ssi_peripheral_is_selected(const SSIPeripheral *p)
{
    const SSIPeripheralClass *ssc = p->spc;

    return (p->cs && ssc->cs_polarity == SSI_CS_HIGH) ||
           (!p->cs && ssc->cs_polarity == SSI_CS_LOW) ||
           ssc->cs_polarity == SSI_CS_NONE;
}

static bool esp_ssi_try_vector(SSIBus *bus, const EspSsiTransfer *xfer)
{
    BusState *b = BUS(bus);
    BusChild *kid;
    unsigned int active_vec = 0;

    if (QTAILQ_EMPTY(&b->children)) {
        if (xfer->rx_lines > 0 && xfer->rx_iov_cnt > 0) {
            iov_memset(xfer->rx_iov, xfer->rx_iov_cnt, 0, 0,
                       esp_ssi_transfer_data_bytes(xfer));
        }
        return true;
    }

    QTAILQ_FOREACH(kid, &b->children, sibling) {
        SSIPeripheral *p = SSI_PERIPHERAL(kid->child);

        if (!ssi_peripheral_is_selected(p)) {
            continue;
        }
        if (!object_dynamic_cast(OBJECT(p), TYPE_ESP_SSI_VECTOR)) {
            return false;
        }
        active_vec++;
    }

    if (active_vec == 0) {
        return false;
    }

    QTAILQ_FOREACH(kid, &b->children, sibling) {
        SSIPeripheral *p = SSI_PERIPHERAL(kid->child);

        if (!ssi_peripheral_is_selected(p)) {
            continue;
        }
        EspSsiVector *vdev = ESP_SSI_VECTOR(p);
        EspSsiVectorClass *vc = ESP_SSI_VECTOR_GET_CLASS(vdev);

        if (!vc->transfer_vec || !vc->transfer_vec(vdev, xfer)) {
            return false;
        }
    }

    return true;
}

static void esp_ssi_transfer_bytewise(SSIBus *bus, const EspSsiTransfer *xfer)
{
    const uint32_t cmd_bytes = (xfer->cmd_bits + 7) / 8;
    const uint32_t addr_bytes = (xfer->addr_bits + 7) / 8;
    const uint32_t dummy_bytes = (xfer->dummy_cycles * xfer->dummy_lines) / 8;
    const uint32_t data_bytes = esp_ssi_transfer_data_bytes(xfer);

    for (uint32_t i = 0; i < cmd_bytes; i++) {
        ssi_transfer(bus, xfer->cmd[i]);
    }
    for (uint32_t i = 0; i < addr_bytes; i++) {
        ssi_transfer(bus, xfer->addr[i]);
    }
    for (uint32_t i = 0; i < dummy_bytes; i++) {
        ssi_transfer(bus, 0x00);
    }

    if (data_bytes == 0) {
        return;
    }

    if (xfer->full_duplex && xfer->tx_lines > 0 && xfer->rx_lines > 0) {
        unsigned int tx_idx = 0;
        unsigned int rx_idx = 0;
        size_t tx_off = 0;
        size_t rx_off = 0;

        for (uint32_t i = 0; i < data_bytes; i++) {
            while (tx_idx < xfer->tx_iov_cnt &&
                   tx_off >= xfer->tx_iov[tx_idx].iov_len) {
                tx_idx++;
                tx_off = 0;
            }
            while (rx_idx < xfer->rx_iov_cnt &&
                   rx_off >= xfer->rx_iov[rx_idx].iov_len) {
                rx_idx++;
                rx_off = 0;
            }
            uint8_t tx_byte = 0;
            if (tx_idx < xfer->tx_iov_cnt) {
                const uint8_t *src = xfer->tx_iov[tx_idx].iov_base;
                tx_byte = src[tx_off++];
            }
            uint32_t res = ssi_transfer(bus, tx_byte);
            if (rx_idx < xfer->rx_iov_cnt) {
                uint8_t *dst = xfer->rx_iov[rx_idx].iov_base;
                dst[rx_off++] = res & 0xFF;
            }
        }
        return;
    }

    if (xfer->tx_lines > 0) {
        uint32_t rem = data_bytes;
        for (unsigned int i = 0; i < xfer->tx_iov_cnt && rem > 0; i++) {
            const uint8_t *src = xfer->tx_iov[i].iov_base;
            const size_t n = MIN(xfer->tx_iov[i].iov_len, rem);
            for (size_t j = 0; j < n; j++) {
                ssi_transfer(bus, src[j]);
            }
            rem -= n;
        }
    }

    if (xfer->rx_lines > 0) {
        uint32_t rem = data_bytes;
        for (unsigned int i = 0; i < xfer->rx_iov_cnt && rem > 0; i++) {
            uint8_t *dst = xfer->rx_iov[i].iov_base;
            const size_t n = MIN(xfer->rx_iov[i].iov_len, rem);
            for (size_t j = 0; j < n; j++) {
                dst[j] = ssi_transfer(bus, xfer->idle_mosi) & 0xFF;
            }
            rem -= n;
        }
    }
}

void esp_ssi_transfer(SSIBus *bus, const EspSsiTransfer *xfer)
{
    if (!bus) {
        return;
    }
    if (esp_ssi_try_vector(bus, xfer)) {
        return;
    }
    esp_ssi_transfer_bytewise(bus, xfer);
}

static const TypeInfo esp_ssi_vector_info = {
    .name       = TYPE_ESP_SSI_VECTOR,
    .parent     = TYPE_INTERFACE,
    .class_size = sizeof(EspSsiVectorClass),
};

static void esp_ssi_vector_register_types(void)
{
    type_register_static(&esp_ssi_vector_info);
}

type_init(esp_ssi_vector_register_types)

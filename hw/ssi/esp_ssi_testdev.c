/*
 * Test SSIPeripheral implementing TYPE_ESP_SSI_VECTOR
 *
 * Provides a simple memory-backed SPI/QSPI device for qtests to verify
 * scatter-gather bulk transfers, multi-segment CS_KEEP_ACTIVE/SCT streaming,
 * full-duplex vectored transfers, and byte-wise ssi_transfer() fallback.
 *
 * Commands:
 * - 0x02 / 0x32: Write data starting at addr (streams across CS_KEEP_ACTIVE)
 * - 0x03 / 0xEB: Read data starting at addr
 * - 0x05: Read 32-byte little-endian metadata of the previous vectored xfer
 * - 0x06: Full-duplex loopback (rx[i] = tx[i] ^ 0x5A)
 * - 0xFE: Decline transfer_vec() (returns false) to exercise byte-wise fallback
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "hw/qdev-properties.h"
#include "hw/ssi/ssi.h"
#include "hw/ssi/esp_ssi_vector.h"

#define TYPE_ESP_SSI_TESTDEV "esp-ssi-testdev"
OBJECT_DECLARE_SIMPLE_TYPE(EspSsiTestdevState, ESP_SSI_TESTDEV)

#define ESP_SSI_TESTDEV_CMD_WRITE       0x02
#define ESP_SSI_TESTDEV_CMD_QUAD_WRITE  0x32
#define ESP_SSI_TESTDEV_CMD_READ        0x03
#define ESP_SSI_TESTDEV_CMD_QUAD_READ   0xEB
#define ESP_SSI_TESTDEV_CMD_STATS       0x05
#define ESP_SSI_TESTDEV_CMD_FD_XOR      0x06
#define ESP_SSI_TESTDEV_CMD_DECLINE     0xFE

struct EspSsiTestdevState {
    SSIPeripheral parent_obj;

    uint32_t buf_size;
    uint8_t *buf;
    uint32_t cursor;
    bool writing;

    uint32_t vec_count;
    uint32_t byte_count;
    uint32_t last_cmd;
    uint32_t last_addr;
    uint32_t last_lines;
    uint32_t last_dummy;
    uint32_t last_iov_cnt;
    uint32_t last_data_bytes;
};

static int esp_ssi_testdev_cs(SSIPeripheral *ss, bool select)
{
    EspSsiTestdevState *s = ESP_SSI_TESTDEV(ss);

    /* SSI_CS_LOW: select == true means line is high (deasserted) */
    if (select) {
        s->writing = false;
        s->cursor = 0;
    }
    return 0;
}

static uint32_t esp_ssi_testdev_byte_transfer(SSIPeripheral *ss, uint32_t val)
{
    EspSsiTestdevState *s = ESP_SSI_TESTDEV(ss);

    s->byte_count++;
    return (val ^ 0xA5U) & 0xFFU;
}

static void esp_ssi_testdev_record(EspSsiTestdevState *s,
                                   const EspSsiTransfer *xfer,
                                   uint32_t data_bytes)
{
    s->vec_count++;
    s->last_cmd = esp_ssi_transfer_cmd_val(xfer) |
                  ((uint32_t)xfer->cmd_bits << 16);
    s->last_addr = esp_ssi_transfer_addr_val(xfer);
    s->last_lines = (uint32_t)xfer->cmd_lines |
                    ((uint32_t)xfer->addr_lines << 8) |
                    ((uint32_t)xfer->tx_lines << 16) |
                    ((uint32_t)xfer->rx_lines << 24);
    s->last_dummy = (uint32_t)xfer->dummy_cycles |
                    ((uint32_t)xfer->dummy_lines << 16) |
                    ((uint32_t)(xfer->full_duplex ? 1 : 0) << 24);
    s->last_iov_cnt = (xfer->tx_iov_cnt & 0xFFFFU) |
                      ((xfer->rx_iov_cnt & 0xFFFFU) << 16);
    s->last_data_bytes = data_bytes;
}

static bool esp_ssi_testdev_transfer_vec(EspSsiVector *vdev,
                                         const EspSsiTransfer *xfer)
{
    EspSsiTestdevState *s = ESP_SSI_TESTDEV(vdev);
    const uint32_t data_bytes = esp_ssi_transfer_data_bytes(xfer);
    const uint16_t cmd = esp_ssi_transfer_cmd_val(xfer);

    if (xfer->cmd_bits > 0 && cmd == ESP_SSI_TESTDEV_CMD_DECLINE) {
        return false;
    }

    if (xfer->cmd_bits > 0 && cmd == ESP_SSI_TESTDEV_CMD_STATS) {
        uint32_t stats[8] = {
            cpu_to_le32(s->vec_count),
            cpu_to_le32(s->byte_count),
            cpu_to_le32(s->last_cmd),
            cpu_to_le32(s->last_addr),
            cpu_to_le32(s->last_lines),
            cpu_to_le32(s->last_dummy),
            cpu_to_le32(s->last_iov_cnt),
            cpu_to_le32(s->last_data_bytes),
        };
        if (xfer->rx_lines > 0 && data_bytes > 0) {
            iov_from_buf(xfer->rx_iov, xfer->rx_iov_cnt, 0, stats,
                         MIN(data_bytes, sizeof(stats)));
        }
        return true;
    }

    esp_ssi_testdev_record(s, xfer, data_bytes);

    if (xfer->cmd_bits == 0) {
        /* Continuation segment under CS_KEEP_ACTIVE / SCT */
        if (s->writing && xfer->tx_lines > 0 && data_bytes > 0) {
            const uint32_t off = s->cursor % s->buf_size;
            const uint32_t first = MIN(data_bytes, s->buf_size - off);
            iov_to_buf(xfer->tx_iov, xfer->tx_iov_cnt, 0, s->buf + off, first);
            if (data_bytes > first) {
                iov_to_buf(xfer->tx_iov, xfer->tx_iov_cnt, first, s->buf,
                           data_bytes - first);
            }
            s->cursor = (off + data_bytes) % s->buf_size;
        }
        return true;
    }

    switch (cmd) {
    case ESP_SSI_TESTDEV_CMD_WRITE:
    case ESP_SSI_TESTDEV_CMD_QUAD_WRITE: {
        const uint32_t off = esp_ssi_transfer_addr_val(xfer) % s->buf_size;
        s->writing = true;
        s->cursor = off;
        if (xfer->tx_lines > 0 && data_bytes > 0) {
            const uint32_t first = MIN(data_bytes, s->buf_size - off);
            iov_to_buf(xfer->tx_iov, xfer->tx_iov_cnt, 0, s->buf + off, first);
            if (data_bytes > first) {
                iov_to_buf(xfer->tx_iov, xfer->tx_iov_cnt, first, s->buf,
                           data_bytes - first);
            }
            s->cursor = (off + data_bytes) % s->buf_size;
        }
        return true;
    }
    case ESP_SSI_TESTDEV_CMD_READ:
    case ESP_SSI_TESTDEV_CMD_QUAD_READ: {
        const uint32_t off = esp_ssi_transfer_addr_val(xfer) % s->buf_size;
        s->writing = false;
        if (xfer->rx_lines > 0 && data_bytes > 0) {
            const uint32_t first = MIN(data_bytes, s->buf_size - off);
            iov_from_buf(xfer->rx_iov, xfer->rx_iov_cnt, 0,
                         s->buf + off, first);
            if (data_bytes > first) {
                iov_from_buf(xfer->rx_iov, xfer->rx_iov_cnt, first,
                             s->buf, data_bytes - first);
            }
        }
        return true;
    }
    case ESP_SSI_TESTDEV_CMD_FD_XOR: {
        s->writing = false;
        if (xfer->full_duplex && xfer->tx_lines > 0 && xfer->rx_lines > 0 &&
            data_bytes > 0) {
            g_autofree uint8_t *tmp = g_malloc(data_bytes);
            iov_to_buf(xfer->tx_iov, xfer->tx_iov_cnt, 0, tmp, data_bytes);
            for (uint32_t i = 0; i < data_bytes; i++) {
                tmp[i] ^= 0x5AU;
            }
            iov_from_buf(xfer->rx_iov, xfer->rx_iov_cnt, 0, tmp, data_bytes);
        }
        return true;
    }
    default:
        return true;
    }
}

static void esp_ssi_testdev_realize(SSIPeripheral *ss, Error **errp)
{
    EspSsiTestdevState *s = ESP_SSI_TESTDEV(ss);

    if (s->buf_size == 0 || s->buf_size > 16 * MiB) {
        error_setg(errp, "size must be between 1 and %u bytes",
                   (uint32_t)(16 * MiB));
        return;
    }
    s->buf = g_malloc0(s->buf_size);
}

static void esp_ssi_testdev_unrealize(DeviceState *dev)
{
    EspSsiTestdevState *s = ESP_SSI_TESTDEV(dev);

    g_free(s->buf);
    s->buf = NULL;
}

static void esp_ssi_testdev_reset_hold(Object *obj, ResetType type)
{
    EspSsiTestdevState *s = ESP_SSI_TESTDEV(obj);

    if (s->buf) {
        memset(s->buf, 0, s->buf_size);
    }
    s->cursor = 0;
    s->writing = false;
    s->vec_count = 0;
    s->byte_count = 0;
    s->last_cmd = 0;
    s->last_addr = 0;
    s->last_lines = 0;
    s->last_dummy = 0;
    s->last_iov_cnt = 0;
    s->last_data_bytes = 0;
}

static Property esp_ssi_testdev_properties[] = {
    DEFINE_PROP_UINT32("size", EspSsiTestdevState, buf_size, 64 * KiB),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp_ssi_testdev_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    SSIPeripheralClass *k = SSI_PERIPHERAL_CLASS(klass);
    EspSsiVectorClass *vc = ESP_SSI_VECTOR_CLASS(klass);

    dc->unrealize = esp_ssi_testdev_unrealize;
    rc->phases.hold = esp_ssi_testdev_reset_hold;
    k->realize = esp_ssi_testdev_realize;
    k->transfer = esp_ssi_testdev_byte_transfer;
    k->set_cs = esp_ssi_testdev_cs;
    k->cs_polarity = SSI_CS_LOW;
    vc->transfer_vec = esp_ssi_testdev_transfer_vec;
    device_class_set_props(dc, esp_ssi_testdev_properties);
}

static const TypeInfo esp_ssi_testdev_info = {
    .name          = TYPE_ESP_SSI_TESTDEV,
    .parent        = TYPE_SSI_PERIPHERAL,
    .instance_size = sizeof(EspSsiTestdevState),
    .class_init    = esp_ssi_testdev_class_init,
    .interfaces    = (InterfaceInfo[]) {
        { TYPE_ESP_SSI_VECTOR },
        { }
    },
};

static void esp_ssi_testdev_register_types(void)
{
    type_register_static(&esp_ssi_testdev_info);
}

type_init(esp_ssi_testdev_register_types)

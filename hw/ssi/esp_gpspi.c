/*
 * Espressif General-Purpose SPI (GP-SPI) master controller
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/bswap.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qapi/error.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/ssi/esp_gpspi.h"

#define ESP_GPSPI_SCT_MAX_SEGMENTS 4096

static void esp_gpspi_update_irq(ESPGpspiState *s)
{
    qemu_set_irq(s->irq, (s->dma_int_raw & s->dma_int_ena) != 0);
}

static void esp_gpspi_drive_cs(ESPGpspiState *s, unsigned cs_idx, bool active)
{
    if (cs_idx >= s->cs_count) {
        return;
    }
    const bool active_high =
        (FIELD_EX32(s->misc, GPSPI_MISC, MASTER_CS_POL) & BIT(cs_idx)) != 0;
    const int level = active ? (active_high ? 1 : 0) : (active_high ? 0 : 1);

    if (qemu_irq_is_connected(s->cs_gpio[cs_idx])) {
        qemu_set_irq(s->cs_gpio[cs_idx], level);
    } else if (s->spi) {
        DeviceState *dev = ssi_get_cs(s->spi, cs_idx);
        if (dev) {
            qemu_irq cs_in = qdev_get_gpio_in_named(dev, SSI_GPIO_CS, 0);
            if (cs_in) {
                qemu_set_irq(cs_in, level);
            }
        }
    }
}

static void esp_gpspi_cs_begin(ESPGpspiState *s)
{
    const uint32_t cs_mask = (1U << s->cs_count) - 1;
    const uint32_t enabled = (~s->misc) & cs_mask;
    const uint32_t release = s->cs_active_mask & ~enabled;

    for (unsigned i = 0; i < s->cs_count; i++) {
        if (release & BIT(i)) {
            esp_gpspi_drive_cs(s, i, false);
        }
    }
    for (unsigned i = 0; i < s->cs_count; i++) {
        if (enabled & BIT(i)) {
            esp_gpspi_drive_cs(s, i, true);
        }
    }
    s->cs_active_mask = enabled;
}

static void esp_gpspi_cs_end(ESPGpspiState *s, bool force_release)
{
    if (!force_release && (s->misc & R_GPSPI_MISC_CS_KEEP_ACTIVE_MASK)) {
        return;
    }
    for (unsigned i = 0; i < s->cs_count; i++) {
        if (s->cs_active_mask & BIT(i)) {
            esp_gpspi_drive_cs(s, i, false);
        }
    }
    s->cs_active_mask = 0;
}

static inline bool esp_gpspi_wr_lsb(const ESPGpspiState *s)
{
    if (s->c3_layout) {
        return (s->ctrl & R_GPSPI_CTRL_C3_WR_BIT_ORDER_MASK) != 0;
    }
    return (FIELD_EX32(s->ctrl, GPSPI_CTRL, WR_BIT_ORDER) & 1) != 0;
}

static inline bool esp_gpspi_rd_lsb(const ESPGpspiState *s)
{
    if (s->c3_layout) {
        return (s->ctrl & R_GPSPI_CTRL_C3_RD_BIT_ORDER_MASK) != 0;
    }
    return (FIELD_EX32(s->ctrl, GPSPI_CTRL, RD_BIT_ORDER) & 1) != 0;
}

static inline uint8_t esp_gpspi_tx_byte(const ESPGpspiState *s, uint8_t val)
{
    return esp_gpspi_wr_lsb(s) ? revbit8(val) : val;
}

static uint8_t esp_gpspi_cmd_lines(const ESPGpspiState *s)
{
    if ((s->user & R_GPSPI_USER_OPI_MODE_MASK) ||
        (s->ctrl & R_GPSPI_CTRL_FCMD_OCT_MASK)) {
        return 8;
    }
    if ((s->user & R_GPSPI_USER_QPI_MODE_MASK) ||
        (s->ctrl & R_GPSPI_CTRL_FCMD_QUAD_MASK)) {
        return 4;
    }
    if (s->ctrl & R_GPSPI_CTRL_FCMD_DUAL_MASK) {
        return 2;
    }
    return 1;
}

static uint8_t esp_gpspi_addr_lines(const ESPGpspiState *s)
{
    if ((s->user & R_GPSPI_USER_OPI_MODE_MASK) ||
        (s->ctrl & R_GPSPI_CTRL_FADDR_OCT_MASK)) {
        return 8;
    }
    if ((s->user & R_GPSPI_USER_QPI_MODE_MASK) ||
        (s->ctrl & R_GPSPI_CTRL_FADDR_QUAD_MASK)) {
        return 4;
    }
    if (s->ctrl & R_GPSPI_CTRL_FADDR_DUAL_MASK) {
        return 2;
    }
    return 1;
}

static uint8_t esp_gpspi_data_lines(const ESPGpspiState *s, bool is_read)
{
    if (s->user & R_GPSPI_USER_OPI_MODE_MASK) {
        return 8;
    }
    if (s->user & R_GPSPI_USER_QPI_MODE_MASK) {
        return 4;
    }
    if (is_read) {
        if (s->ctrl & R_GPSPI_CTRL_FREAD_OCT_MASK) {
            return 8;
        }
        if (s->ctrl & R_GPSPI_CTRL_FREAD_QUAD_MASK) {
            return 4;
        }
        if (s->ctrl & R_GPSPI_CTRL_FREAD_DUAL_MASK) {
            return 2;
        }
    } else {
        if (s->user & R_GPSPI_USER_FWRITE_OCT_MASK) {
            return 8;
        }
        if (s->user & R_GPSPI_USER_FWRITE_QUAD_MASK) {
            return 4;
        }
        if (s->user & R_GPSPI_USER_FWRITE_DUAL_MASK) {
            return 2;
        }
    }
    return 1;
}

static void esp_gpspi_read_cpu_buf(const ESPGpspiState *s, uint8_t *dst,
                                   uint32_t len, bool highpart)
{
    const uint32_t base_word = highpart ? 8 : 0;
    const uint32_t cap = (ESP_GPSPI_BUF_WORDS - base_word) * sizeof(uint32_t);
    const uint32_t n = MIN(len, cap);

    for (uint32_t i = 0; i < n; i++) {
        uint32_t word = s->data_buf[base_word + i / 4];
        dst[i] = (word >> ((i % 4) * 8)) & 0xFF;
    }
    if (len > n) {
        memset(dst + n, 0, len - n);
    }
}

static void esp_gpspi_write_cpu_buf(ESPGpspiState *s, const uint8_t *src,
                                    uint32_t len, bool highpart)
{
    const uint32_t base_word = highpart ? 8 : 0;
    const uint32_t cap = (ESP_GPSPI_BUF_WORDS - base_word) * sizeof(uint32_t);
    const uint32_t n = MIN(len, cap);

    for (uint32_t i = 0; i < n; i++) {
        uint32_t *word = &s->data_buf[base_word + i / 4];
        const unsigned shift = (i % 4) * 8;
        *word = (*word & ~(0xFFU << shift)) | ((uint32_t)src[i] << shift);
    }
}

static void esp_gpspi_revbit_iov(const struct iovec *iov, unsigned int iov_cnt)
{
    for (unsigned int i = 0; i < iov_cnt; i++) {
        uint8_t *p = iov[i].iov_base;
        for (size_t j = 0; j < iov[i].iov_len; j++) {
            p[j] = revbit8(p[j]);
        }
    }
}

static void esp_gpspi_run_segment(ESPGpspiState *s, ESPGdmaStream *tx_stream,
                                  ESPGdmaStream *rx_stream)
{
    const bool has_cmd = (s->user & R_GPSPI_USER_USR_COMMAND_MASK) != 0;
    const bool has_addr = (s->user & R_GPSPI_USER_USR_ADDR_MASK) != 0;
    const bool has_dummy = (s->user & R_GPSPI_USER_USR_DUMMY_MASK) != 0 &&
                           (s->user & R_GPSPI_USER_USR_DUMMY_IDLE_MASK) == 0;
    const bool has_tx = (s->user & R_GPSPI_USER_USR_MOSI_MASK) != 0;
    const bool has_rx = (s->user & R_GPSPI_USER_USR_MISO_MASK) != 0;
    const bool dma_tx = (s->dma_conf & R_GPSPI_DMA_CONF_DMA_TX_ENA_MASK) != 0;
    const bool dma_rx = (s->dma_conf & R_GPSPI_DMA_CONF_DMA_RX_ENA_MASK) != 0;
    const bool wr_lsb = esp_gpspi_wr_lsb(s);
    const bool rd_lsb = esp_gpspi_rd_lsb(s);

    EspSsiTransfer xfer = {
        .idle_mosi = (s->ctrl & R_GPSPI_CTRL_D_POL_MASK) ? 0xFF : 0x00,
    };

    esp_gpspi_cs_begin(s);

    /* Phase 1: Command (1..16 bits, low byte first per spi_ll_set_command) */
    if (has_cmd) {
        const uint32_t cmd_bits =
            FIELD_EX32(s->user2, GPSPI_USER2, USR_COMMAND_BITLEN) + 1;
        const uint32_t cmd_bytes = (cmd_bits + 7) / 8;
        const uint16_t cmd_val =
            FIELD_EX32(s->user2, GPSPI_USER2, USR_COMMAND_VALUE);

        xfer.cmd_bits = cmd_bits;
        xfer.cmd_lines = esp_gpspi_cmd_lines(s);
        for (uint32_t i = 0; i < cmd_bytes; i++) {
            uint8_t b = (cmd_val >> (i * 8)) & 0xFF;
            xfer.cmd[i] = esp_gpspi_tx_byte(s, b);
        }
    }

    /* Phase 2: Address (1..32 bits, left-aligned MSB first in SPI_ADDR) */
    if (has_addr) {
        const uint32_t addr_bits =
            FIELD_EX32(s->user1, GPSPI_USER1, USR_ADDR_BITLEN) + 1;
        const uint32_t addr_bytes = (addr_bits + 7) / 8;

        xfer.addr_bits = addr_bits;
        xfer.addr_lines = esp_gpspi_addr_lines(s);
        for (uint32_t i = 0; i < addr_bytes; i++) {
            uint8_t b = (s->addr >> (24 - i * 8)) & 0xFF;
            xfer.addr[i] = esp_gpspi_tx_byte(s, b);
        }
    }

    /* Phase 3: Dummy cycles */
    if (has_dummy) {
        xfer.dummy_cycles =
            FIELD_EX32(s->user1, GPSPI_USER1, USR_DUMMY_CYCLELEN) + 1;
        xfer.dummy_lines = has_addr
            ? esp_gpspi_addr_lines(s)
            : esp_gpspi_data_lines(s, has_rx);
    }

    /* Phase 4: Data (full-duplex or half-duplex, CPU buffer or GDMA) */
    ESPGdmaStream local_tx_stream = { 0 };
    ESPGdmaStream local_rx_stream = { 0 };
    ESPGdmaMap tx_map = { 0 };
    ESPGdmaMap rx_map = { 0 };
    uint8_t cpu_tx_stack[ESP_GPSPI_BUF_WORDS * sizeof(uint32_t)];
    uint8_t cpu_rx_stack[ESP_GPSPI_BUF_WORDS * sizeof(uint32_t)];
    g_autofree uint8_t *tx_heap = NULL;
    g_autofree uint8_t *rx_heap = NULL;
    g_autofree uint8_t *tx_lsb_buf = NULL;
    struct iovec tx_single_iov = { 0 };
    struct iovec rx_single_iov = { 0 };
    uint32_t data_bytes = 0;

    if (has_tx || has_rx) {
        xfer.data_bits =
            FIELD_EX32(s->ms_dlen, GPSPI_MS_DLEN, MS_DATA_BITLEN) + 1;
        data_bytes = esp_ssi_transfer_data_bytes(&xfer);
        const uint8_t tx_lines = has_tx ? esp_gpspi_data_lines(s, false) : 0;
        const uint8_t rx_lines = has_rx ? esp_gpspi_data_lines(s, true) : 0;

        xfer.tx_lines = tx_lines;
        xfer.rx_lines = rx_lines;
        xfer.full_duplex =
            (s->user & R_GPSPI_USER_DOUTDIN_MASK) != 0 &&
            (s->user & R_GPSPI_USER_SIO_MASK) == 0 &&
            has_tx && has_rx && tx_lines == 1 && rx_lines == 1;

        if (has_tx) {
            if (dma_tx) {
                bool ok = false;
                if (tx_stream) {
                    ok = esp_gdma_stream_map(tx_stream, data_bytes, &tx_map);
                } else if (s->gdma) {
                    uint32_t chan = 0;
                    if (esp_gdma_get_channel_periph(s->gdma, s->gdma_periph,
                                                    ESP_GDMA_OUT_IDX, &chan) &&
                        esp_gdma_stream_open(&local_tx_stream, s->gdma, chan,
                                             ESP_GDMA_OUT_IDX)) {
                        ok = esp_gdma_stream_map(&local_tx_stream, data_bytes,
                                                 &tx_map);
                    }
                }
                if (ok) {
                    xfer.tx_iov = tx_map.iov;
                    xfer.tx_iov_cnt = tx_map.iov_cnt;
                } else {
                    s->dma_int_raw |= GPSPI_INT_DMA_OUTFIFO_EMPTY_ERR;
                    tx_heap = g_malloc0(data_bytes);
                    tx_single_iov.iov_base = tx_heap;
                    tx_single_iov.iov_len = data_bytes;
                    xfer.tx_iov = &tx_single_iov;
                    xfer.tx_iov_cnt = 1;
                }
            } else {
                const bool highpart =
                    (s->user & R_GPSPI_USER_USR_MOSI_HIGHPART_MASK) != 0;
                uint8_t *buf = (data_bytes <= sizeof(cpu_tx_stack))
                    ? cpu_tx_stack : (tx_heap = g_malloc0(data_bytes));
                esp_gpspi_read_cpu_buf(s, buf, data_bytes, highpart);
                tx_single_iov.iov_base = buf;
                tx_single_iov.iov_len = data_bytes;
                xfer.tx_iov = &tx_single_iov;
                xfer.tx_iov_cnt = 1;
            }

            if (wr_lsb && data_bytes > 0) {
                tx_lsb_buf = g_malloc(data_bytes);
                iov_to_buf(xfer.tx_iov, xfer.tx_iov_cnt, 0,
                           tx_lsb_buf, data_bytes);
                for (uint32_t i = 0; i < data_bytes; i++) {
                    tx_lsb_buf[i] = revbit8(tx_lsb_buf[i]);
                }
                tx_single_iov.iov_base = tx_lsb_buf;
                tx_single_iov.iov_len = data_bytes;
                xfer.tx_iov = &tx_single_iov;
                xfer.tx_iov_cnt = 1;
            }
        }

        if (has_rx) {
            if (dma_rx) {
                bool ok = false;
                if (rx_stream) {
                    if (!rx_stream->active && !rx_stream->error && s->gdma) {
                        uint32_t chan = 0;
                        if (esp_gdma_get_channel_periph(s->gdma, s->gdma_periph,
                                                        ESP_GDMA_IN_IDX,
                                                        &chan)) {
                            esp_gdma_stream_open(rx_stream, s->gdma, chan,
                                                 ESP_GDMA_IN_IDX);
                        }
                    }
                    if (rx_stream->active) {
                        ok = esp_gdma_stream_map(rx_stream, data_bytes,
                                                 &rx_map);
                    }
                } else if (s->gdma) {
                    uint32_t chan = 0;
                    if (esp_gdma_get_channel_periph(s->gdma, s->gdma_periph,
                                                    ESP_GDMA_IN_IDX, &chan) &&
                        esp_gdma_stream_open(&local_rx_stream, s->gdma, chan,
                                             ESP_GDMA_IN_IDX)) {
                        ok = esp_gdma_stream_map(&local_rx_stream, data_bytes,
                                                 &rx_map);
                    }
                }
                if (ok) {
                    xfer.rx_iov = rx_map.iov;
                    xfer.rx_iov_cnt = rx_map.iov_cnt;
                } else {
                    s->dma_int_raw |= GPSPI_INT_DMA_INFIFO_FULL_ERR;
                    rx_heap = g_malloc0(data_bytes);
                    rx_single_iov.iov_base = rx_heap;
                    rx_single_iov.iov_len = data_bytes;
                    xfer.rx_iov = &rx_single_iov;
                    xfer.rx_iov_cnt = 1;
                }
            } else {
                uint8_t *buf = (data_bytes <= sizeof(cpu_rx_stack))
                    ? cpu_rx_stack : (rx_heap = g_malloc0(data_bytes));
                memset(buf, 0, data_bytes);
                rx_single_iov.iov_base = buf;
                rx_single_iov.iov_len = data_bytes;
                xfer.rx_iov = &rx_single_iov;
                xfer.rx_iov_cnt = 1;
            }
        }
    }

    esp_ssi_transfer(s->spi, &xfer);

    if (has_rx && data_bytes > 0) {
        if (rd_lsb) {
            esp_gpspi_revbit_iov(xfer.rx_iov, xfer.rx_iov_cnt);
        }
        if (!dma_rx) {
            const bool highpart =
                (s->user & R_GPSPI_USER_USR_MISO_HIGHPART_MASK) != 0;
            esp_gpspi_write_cpu_buf(s, rx_single_iov.iov_base, data_bytes,
                                    highpart);
        }
    }

    esp_gdma_map_unmap(&tx_map);
    esp_gdma_map_unmap(&rx_map);
    esp_gdma_stream_close(&local_tx_stream);
    esp_gdma_stream_close(&local_rx_stream);

    esp_gpspi_cs_end(s, false);
}

static void esp_gpspi_write_conf_reg(ESPGpspiState *s, hwaddr addr,
                                     uint32_t val)
{
    switch (addr) {
    case A_GPSPI_ADDR:
        s->addr = val;
        break;
    case A_GPSPI_CTRL:
        s->ctrl = val;
        break;
    case A_GPSPI_CLOCK:
        s->clock = val;
        break;
    case A_GPSPI_USER:
        s->user = val;
        break;
    case A_GPSPI_USER1:
        s->user1 = val;
        break;
    case A_GPSPI_USER2:
        s->user2 = val;
        break;
    case A_GPSPI_MS_DLEN:
        s->ms_dlen = val & R_GPSPI_MS_DLEN_MS_DATA_BITLEN_MASK;
        break;
    case A_GPSPI_MISC:
        s->misc = val;
        break;
    case A_GPSPI_DIN_MODE:
        s->din_mode = val;
        break;
    case A_GPSPI_DIN_NUM:
        s->din_num = val;
        break;
    case A_GPSPI_DOUT_MODE:
        s->dout_mode = val;
        break;
    case A_GPSPI_DMA_CONF:
        s->dma_conf = val & ~(R_GPSPI_DMA_CONF_DMA_OUTFIFO_EMPTY_MASK |
                              R_GPSPI_DMA_CONF_DMA_INFIFO_FULL_MASK |
                              R_GPSPI_DMA_CONF_RX_AFIFO_RST_MASK |
                              R_GPSPI_DMA_CONF_BUF_AFIFO_RST_MASK |
                              R_GPSPI_DMA_CONF_DMA_AFIFO_RST_MASK);
        break;
    case A_GPSPI_DMA_INT_ENA:
        s->dma_int_ena = val & GPSPI_INT_ALL_MASK;
        break;
    case A_GPSPI_DMA_INT_CLR:
        s->dma_int_raw &= ~(val & GPSPI_INT_ALL_MASK);
        break;
    default:
        break;
    }
}

/*
 * Segmented-Configure-Transfer (SCT) mode on SPI2: each segment begins with a
 * configuration buffer read from the GDMA TX stream (1 bitmap word + 1 word
 * per set bit in [14:1] mapping to registers 0x04..0x38), followed by the
 * segment's SPI transaction, repeating while USER.USR_CONF_NXT is set.
 */
static void esp_gpspi_run_sct(ESPGpspiState *s)
{
    uint32_t tx_chan = 0;
    ESPGdmaStream tx_stream = { 0 };
    ESPGdmaStream rx_stream = { 0 };
    bool magic_err = false;

    if (!s->gdma ||
        !esp_gdma_get_channel_periph(s->gdma, s->gdma_periph,
                                     ESP_GDMA_OUT_IDX, &tx_chan) ||
        !esp_gdma_stream_open(&tx_stream, s->gdma, tx_chan, ESP_GDMA_OUT_IDX)) {
        s->dma_int_raw |= GPSPI_INT_DMA_OUTFIFO_EMPTY_ERR;
        esp_gpspi_update_irq(s);
        return;
    }

    const uint32_t expected_magic =
        FIELD_EX32(s->slave, GPSPI_SLAVE, DMA_SEG_MAGIC_VALUE);

    for (unsigned seg = 0; seg < ESP_GPSPI_SCT_MAX_SEGMENTS; seg++) {
        uint32_t bitmap_le = 0;
        if (!esp_gdma_stream_read(&tx_stream, (uint8_t *)&bitmap_le,
                                  sizeof(bitmap_le))) {
            s->dma_int_raw |= GPSPI_INT_DMA_OUTFIFO_EMPTY_ERR;
            break;
        }
        const uint32_t bitmap_word = le32_to_cpu(bitmap_le);
        const uint32_t magic = extract32(bitmap_word, 28, 4);

        if (magic != expected_magic) {
            s->dma_int_raw |= GPSPI_INT_SEG_MAGIC_ERR;
            magic_err = true;
            break;
        }

        for (unsigned bit = 1; bit <= 14; bit++) {
            if (bitmap_word & BIT(bit)) {
                uint32_t reg_le = 0;
                if (!esp_gdma_stream_read(&tx_stream, (uint8_t *)&reg_le,
                                          sizeof(reg_le))) {
                    s->dma_int_raw |= GPSPI_INT_DMA_OUTFIFO_EMPTY_ERR;
                    goto done;
                }
                esp_gpspi_write_conf_reg(s, bit * 4, le32_to_cpu(reg_le));
            }
        }

        esp_gpspi_run_segment(s, &tx_stream, &rx_stream);

        if (!(s->user & R_GPSPI_USER_USR_CONF_NXT_MASK)) {
            break;
        }
    }

done:
    esp_gdma_stream_close(&tx_stream);
    esp_gdma_stream_close(&rx_stream);
    if (!magic_err) {
        s->dma_int_raw |= GPSPI_INT_DMA_SEG_TRANS_DONE | GPSPI_INT_TRANS_DONE;
    }
    esp_gpspi_update_irq(s);
}

static void esp_gpspi_start_transaction(ESPGpspiState *s)
{
    if (s->has_sct && (s->slave & R_GPSPI_SLAVE_USR_CONF_MASK)) {
        esp_gpspi_run_sct(s);
    } else {
        esp_gpspi_run_segment(s, NULL, NULL);
        s->dma_int_raw |= GPSPI_INT_TRANS_DONE;
        esp_gpspi_update_irq(s);
    }
}

static uint32_t esp_gpspi_read32(ESPGpspiState *s, hwaddr addr)
{
    switch (addr) {
    case A_GPSPI_CMD:
        /* UPDATE and USR auto-clear once complete */
        return s->cmd & R_GPSPI_CMD_CONF_BITLEN_MASK;
    case A_GPSPI_ADDR:
        return s->addr;
    case A_GPSPI_CTRL:
        return s->ctrl;
    case A_GPSPI_CLOCK:
        return s->clock;
    case A_GPSPI_USER:
        return s->user;
    case A_GPSPI_USER1:
        return s->user1;
    case A_GPSPI_USER2:
        return s->user2;
    case A_GPSPI_MS_DLEN:
        return s->ms_dlen;
    case A_GPSPI_MISC:
        return s->misc;
    case A_GPSPI_DIN_MODE:
        return s->din_mode;
    case A_GPSPI_DIN_NUM:
        return s->din_num;
    case A_GPSPI_DOUT_MODE:
        return s->dout_mode;
    case A_GPSPI_DMA_CONF:
        return s->dma_conf | R_GPSPI_DMA_CONF_DMA_OUTFIFO_EMPTY_MASK;
    case A_GPSPI_DMA_INT_ENA:
        return s->dma_int_ena;
    case A_GPSPI_DMA_INT_CLR:
    case A_GPSPI_DMA_INT_SET:
        return 0;
    case A_GPSPI_DMA_INT_RAW:
        return s->dma_int_raw;
    case A_GPSPI_DMA_INT_ST:
        return s->dma_int_raw & s->dma_int_ena;
    case A_GPSPI_W0 ... A_GPSPI_W15:
        return s->data_buf[(addr - A_GPSPI_W0) / sizeof(uint32_t)];
    case A_GPSPI_SLAVE:
        return s->slave;
    case A_GPSPI_SLAVE1:
        return s->slave1;
    case A_GPSPI_CLK_GATE:
        return s->clk_gate;
    case A_GPSPI_DATE:
        return s->date;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "%s: read from unknown offset 0x%" HWADDR_PRIx "\n",
                      __func__, addr);
        return 0;
    }
}

static uint64_t esp_gpspi_read(void *opaque, hwaddr addr, unsigned int size)
{
    ESPGpspiState *s = ESP_GPSPI(opaque);
    ESPGpspiClass *klass = ESP_GPSPI_GET_CLASS(s);
    const hwaddr aligned = addr & ~3ULL;
    const uint32_t val = klass->reg_read(s, aligned);

    if (size < 4 || (addr & 3U)) {
        const unsigned shift = (addr & 3U) * 8U;
        const uint32_t mask = (size >= 4)
            ? UINT32_MAX : ((1U << (size * 8U)) - 1U);
        return (val >> shift) & mask;
    }
    return val;
}

static void esp_gpspi_write32(ESPGpspiState *s, hwaddr addr, uint32_t val)
{
    switch (addr) {
    case A_GPSPI_CMD:
        s->cmd = val & R_GPSPI_CMD_CONF_BITLEN_MASK;
        if (val & R_GPSPI_CMD_USR_MASK) {
            esp_gpspi_start_transaction(s);
        }
        break;
    case A_GPSPI_ADDR ... A_GPSPI_DMA_CONF:
        esp_gpspi_write_conf_reg(s, addr, val);
        break;
    case A_GPSPI_DMA_INT_ENA:
        s->dma_int_ena = val & GPSPI_INT_ALL_MASK;
        esp_gpspi_update_irq(s);
        break;
    case A_GPSPI_DMA_INT_CLR:
        s->dma_int_raw &= ~(val & GPSPI_INT_ALL_MASK);
        esp_gpspi_update_irq(s);
        break;
    case A_GPSPI_DMA_INT_RAW:
        if (s->c3_layout) {
            /* ESP32-C3 has no DMA_INT_SET; software writes DMA_INT_RAW directly. */
            s->dma_int_raw = val & GPSPI_INT_ALL_MASK;
        } else {
            /* R/WTC in TRM */
            s->dma_int_raw &= ~(val & GPSPI_INT_ALL_MASK);
        }
        esp_gpspi_update_irq(s);
        break;
    case A_GPSPI_DMA_INT_SET:
        if (!s->c3_layout) {
            s->dma_int_raw |= (val & GPSPI_INT_ALL_MASK);
            esp_gpspi_update_irq(s);
        }
        break;
    case A_GPSPI_W0 ... A_GPSPI_W15:
        s->data_buf[(addr - A_GPSPI_W0) / sizeof(uint32_t)] = val;
        break;
    case A_GPSPI_SLAVE:
        if (val & R_GPSPI_SLAVE_SOFT_RESET_MASK) {
            esp_gpspi_cs_end(s, true);
        }
        s->slave = val & ~R_GPSPI_SLAVE_SOFT_RESET_MASK;
        break;
    case A_GPSPI_SLAVE1:
        s->slave1 = val;
        break;
    case A_GPSPI_CLK_GATE:
        s->clk_gate = val & 0x7;
        break;
    case A_GPSPI_DATE:
        s->date = val & 0x0FFFFFFFU;
        break;
    default:
        qemu_log_mask(LOG_UNIMP,
                      "%s: write 0x%x to unknown offset 0x%" HWADDR_PRIx "\n",
                      __func__, val, addr);
        break;
    }
}

static void esp_gpspi_write(void *opaque, hwaddr addr, uint64_t value,
                            unsigned int size)
{
    ESPGpspiState *s = ESP_GPSPI(opaque);
    ESPGpspiClass *klass = ESP_GPSPI_GET_CLASS(s);
    const hwaddr aligned = addr & ~3ULL;
    uint32_t val = (uint32_t)value;

    if (size < 4 || (addr & 3U)) {
        const unsigned shift = (addr & 3U) * 8U;
        const uint32_t mask = ((1U << (size * 8U)) - 1U) << shift;
        const uint32_t cur = klass->reg_read(s, aligned);
        val = (cur & ~mask) | ((val << shift) & mask);
    }
    klass->reg_write(s, aligned, val);
}

static const MemoryRegionOps esp_gpspi_ops = {
    .read = esp_gpspi_read,
    .write = esp_gpspi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .valid.unaligned = true,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
    .impl.unaligned = true,
};

static void esp_gpspi_reset_hold(Object *obj, ResetType type)
{
    ESPGpspiState *s = ESP_GPSPI(obj);

    s->cmd = 0;
    s->addr = 0;
    s->ctrl = R_GPSPI_CTRL_Q_POL_MASK | R_GPSPI_CTRL_D_POL_MASK |
              R_GPSPI_CTRL_HOLD_POL_MASK | R_GPSPI_CTRL_WP_POL_MASK;
    s->clock = R_GPSPI_CLOCK_CLK_EQU_SYSCLK_MASK |
               FIELD_DP32(0, GPSPI_CLOCK, CLKCNT_N, 3) |
               FIELD_DP32(0, GPSPI_CLOCK, CLKCNT_H, 1) |
               FIELD_DP32(0, GPSPI_CLOCK, CLKCNT_L, 3);
    s->user = R_GPSPI_USER_USR_COMMAND_MASK | R_GPSPI_USER_CS_SETUP_MASK |
              R_GPSPI_USER_CS_HOLD_MASK;
    s->user1 = FIELD_DP32(0, GPSPI_USER1, USR_ADDR_BITLEN, 23) |
               FIELD_DP32(0, GPSPI_USER1, CS_HOLD_TIME, 1) |
               R_GPSPI_USER1_MST_WFULL_ERR_END_EN_MASK |
               FIELD_DP32(0, GPSPI_USER1, USR_DUMMY_CYCLELEN, 7);
    s->user2 = FIELD_DP32(0, GPSPI_USER2, USR_COMMAND_BITLEN, 7) |
               R_GPSPI_USER2_MST_REMPTY_ERR_END_EN_MASK;
    s->ms_dlen = 0;
    s->misc = R_GPSPI_MISC_CS1_DIS_MASK | R_GPSPI_MISC_CS2_DIS_MASK |
              R_GPSPI_MISC_CS3_DIS_MASK | R_GPSPI_MISC_CS4_DIS_MASK |
              R_GPSPI_MISC_CS5_DIS_MASK;
    s->din_mode = 0;
    s->din_num = 0;
    s->dout_mode = 0;
    s->dma_conf = 0;
    s->dma_int_ena = 0;
    s->dma_int_raw = 0;
    memset(s->data_buf, 0, sizeof(s->data_buf));
    s->slave = FIELD_DP32(0, GPSPI_SLAVE, DMA_SEG_MAGIC_VALUE, 10);
    s->slave1 = 0;
    s->clk_gate = 0;
    s->date = s->date_reset;
    s->cs_active_mask = 0;

    esp_gpspi_update_irq(s);
    for (unsigned i = 0; i < s->cs_count; i++) {
        esp_gpspi_drive_cs(s, i, false);
    }
}

static void esp_gpspi_realize(DeviceState *dev, Error **errp)
{
    ESPGpspiState *s = ESP_GPSPI(dev);

    if (s->cs_count == 0 || s->cs_count > ESP_GPSPI_MAX_CS) {
        error_setg(errp, "cs-count must be between 1 and %d", ESP_GPSPI_MAX_CS);
        return;
    }

    s->spi = ssi_create_bus(dev, s->bus_name ? s->bus_name : "spi");
    qdev_init_gpio_out_named(dev, s->cs_gpio, SSI_GPIO_CS, s->cs_count);
}

static void esp_gpspi_init(Object *obj)
{
    ESPGpspiState *s = ESP_GPSPI(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &esp_gpspi_ops, s,
                          TYPE_ESP_GPSPI, ESP_GPSPI_IO_SIZE);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
}

static Property esp_gpspi_properties[] = {
    DEFINE_PROP_STRING("bus-name", ESPGpspiState, bus_name),
    DEFINE_PROP_UINT32("cs-count", ESPGpspiState, cs_count, ESP_GPSPI_MAX_CS),
    DEFINE_PROP_UINT32("gdma-periph", ESPGpspiState, gdma_periph, GDMA_SPI2),
    DEFINE_PROP_BOOL("has-sct", ESPGpspiState, has_sct, true),
    DEFINE_PROP_BOOL("c3-layout", ESPGpspiState, c3_layout, false),
    DEFINE_PROP_UINT32("date", ESPGpspiState, date_reset, ESP_GPSPI_P4_DATE),
    DEFINE_PROP_LINK("gdma", ESPGpspiState, gdma, TYPE_ESP_GDMA,
                     ESPGdmaState *),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp_gpspi_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    ESPGpspiClass *gc = ESP_GPSPI_CLASS(klass);

    gc->reg_read = esp_gpspi_read32;
    gc->reg_write = esp_gpspi_write32;
    rc->phases.hold = esp_gpspi_reset_hold;
    dc->realize = esp_gpspi_realize;
    device_class_set_props(dc, esp_gpspi_properties);
}

static const TypeInfo esp_gpspi_info = {
    .name = TYPE_ESP_GPSPI,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESPGpspiState),
    .instance_init = esp_gpspi_init,
    .class_size = sizeof(ESPGpspiClass),
    .class_init = esp_gpspi_class_init,
};

static void esp_gpspi_register_types(void)
{
    type_register_static(&esp_gpspi_info);
}

type_init(esp_gpspi_register_types)

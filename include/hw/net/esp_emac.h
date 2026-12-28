/*
 * Espressif Synopsys DesignWare Ethernet MAC (EMAC/GMAC) emulation
 *
 * Models the Synopsys DesignWare 10/100/1000 Ethernet MAC (DWMAC 3.70a)
 * with enhanced 32-byte DMA descriptors, built-in IEEE 802.3 MII/GMII PHY,
 * MAC address filtering, TX/RX checksum offload, PMT Wake-on-LAN, and
 * IEEE 1588v2 PTP hardware timestamping.
 *
 * Exposed SysBus MMIO regions:
 *   0: MAC + IEEE 1588v2 PTP registers (0x1000 bytes; PTP at +0x700)
 *   1: DMA registers (0x1000 bytes)
 *
 * Separate MAC and DMA regions allow mapping directly onto ESP32-S31 and
 * ESP32-P4 (MAC at +0x0000, DMA at +0x1000) as well as ESP32 (DMA at
 * +0x0000, MAC at +0x1000).
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

#include "hw/irq.h"
#include "hw/sysbus.h"
#include "net/net.h"
#include "qemu/timer.h"

#define TYPE_ESP_EMAC "esp_emac"
OBJECT_DECLARE_SIMPLE_TYPE(ESPEmacState, ESP_EMAC)

#define ESP_EMAC_MAC_IO_SIZE        0x1000
#define ESP_EMAC_DMA_IO_SIZE        0x1000

/*
 * Maximum number of additional MAC address filter registers (1..15).
 * Hardware synthesis on ESP32 / ESP32-P4 / ESP32-S31 implements 8
 * additional slots (Address 1..8) beyond primary Address 0.
 */
#define ESP_EMAC_MAX_ADDR_SLOTS     15
#define ESP_EMAC_PHY_REG_COUNT      32

/* Active PHY interface select values (DWMAC ACTPHYIF / phy_intf_sel) */
#define ESP_EMAC_PHY_INTF_MII       0
#define ESP_EMAC_PHY_INTF_RGMII     1
#define ESP_EMAC_PHY_INTF_RMII      4

#define ESP_EMAC_RESET_GPIO         "esp-emac-reset"

typedef struct ESPEmacState {
    SysBusDevice parent_obj;

    MemoryRegion mac_iomem;
    MemoryRegion dma_iomem;
    qemu_irq irq;

    NICState *nic;
    NICConf conf;

    /* Configurable SoC capabilities */
    uint8_t phy_addr;
    uint16_t phy_id1;
    uint16_t phy_id2;
    uint8_t max_mac_addrs;
    bool support_1000m;
    bool support_ptp;
    uint32_t ptp_clk_hz;
    uint8_t phy_intf_sel;

    /* MAC registers */
    uint32_t mac_config;
    uint32_t mac_frame_filter;
    uint32_t mac_hash_high;
    uint32_t mac_hash_low;
    uint32_t mac_gmii_addr;
    uint32_t mac_gmii_data;
    uint32_t mac_flow_ctrl;
    uint32_t mac_vlan_tag;
    uint32_t mac_pmt_rwuffr[8];
    uint32_t mac_pmt_csr;
    uint32_t mac_lpi_csr;
    uint32_t mac_lpi_timers;
    uint32_t mac_int_status;
    uint32_t mac_int_mask;
    uint32_t mac_addr0_hi;
    uint32_t mac_addr0_lo;
    uint32_t mac_addr_hi[ESP_EMAC_MAX_ADDR_SLOTS];
    uint32_t mac_addr_lo[ESP_EMAC_MAX_ADDR_SLOTS];
    uint32_t mac_rgmii_status;
    uint32_t mac_wdog_to;

    /* IEEE 1588v2 PTP registers and clock state */
    uint32_t ptp_tscr;
    uint32_t ptp_ssir;
    uint32_t ptp_stsur;
    uint32_t ptp_stnsur;
    uint32_t ptp_tsar;
    uint32_t ptp_ttsr;
    uint32_t ptp_ttnsr;
    uint32_t ptp_sthwsr;
    uint32_t ptp_tssr;
    uint32_t ptp_ppscr;
    uint32_t ptp_aux_ns;
    uint32_t ptp_aux_s;
    uint32_t ptp_av_ctrl;
    uint32_t ptp_pps_regs[20];

    int64_t ptp_base_vns;
    uint64_t ptp_base_ns;
    QEMUTimer ptp_timer;

    /* DMA registers */
    uint32_t dma_bus_mode;
    uint32_t dma_rx_base_addr;
    uint32_t dma_tx_base_addr;
    uint32_t dma_status;
    uint32_t dma_op_mode;
    uint32_t dma_intr_en;
    uint32_t dma_missed_frame;
    uint32_t dma_rx_intr_wdt;
    uint32_t dma_axi_bus_mode;
    uint32_t dma_curr_tx_desc;
    uint32_t dma_curr_rx_desc;
    uint32_t dma_curr_tx_buf;
    uint32_t dma_curr_rx_buf;

    /* Built-in IEEE 802.3 MII/GMII PHY */
    uint16_t phy_regs[ESP_EMAC_PHY_REG_COUNT];
    uint16_t phy_mmd_devad;
    uint16_t phy_mmd_addr;
    uint16_t phy_mmd_data;
} ESPEmacState;

void esp_emac_set_phy_intf(ESPEmacState *s, uint8_t phy_intf_sel);
void esp_emac_set_ptp_clk_hz(ESPEmacState *s, uint32_t clk_hz);

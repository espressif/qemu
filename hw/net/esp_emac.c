/*
 * Espressif Synopsys DesignWare Ethernet MAC (EMAC/GMAC) emulation
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include <zlib.h>
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "hw/qdev-properties.h"
#include "hw/net/mii.h"
#include "hw/net/esp_emac.h"
#include "net/checksum.h"
#include "net/eth.h"
#include "sysemu/dma.h"

/* ---- MAC register offsets (region 0, 0x000..0xFFF) ---- */
#define MAC_CONFIG_OFF              0x000
#define MAC_FRAME_FILTER_OFF        0x004
#define MAC_HASH_HIGH_OFF           0x008
#define MAC_HASH_LOW_OFF            0x00C
#define MAC_GMII_ADDR_OFF           0x010
#define MAC_GMII_DATA_OFF           0x014
#define MAC_FLOW_CTRL_OFF           0x018
#define MAC_VLAN_TAG_OFF            0x01C
#define MAC_VERSION_OFF             0x020
#define MAC_DEBUG_OFF               0x024
#define MAC_PMT_RWUFFR_OFF          0x028
#define MAC_PMT_CSR_OFF             0x02C
#define MAC_LPI_CSR_OFF             0x030
#define MAC_LPI_TIMERS_OFF          0x034
#define MAC_INT_STATUS_OFF          0x038
#define MAC_INT_MASK_OFF            0x03C
#define MAC_ADDR0_HI_OFF            0x040
#define MAC_ADDR0_LO_OFF            0x044
#define MAC_ADDR1_HI_OFF            0x048
#define MAC_ADDR15_LO_OFF           0x0BC
#define MAC_RGMII_STATUS_OFF        0x0D8
#define MAC_WDOG_TO_OFF             0x0DC

/* ---- IEEE 1588v2 PTP register offsets (region 0, 0x700..0x7B0) ---- */
#define PTP_TSCR_OFF                0x700
#define PTP_SSIR_OFF                0x704
#define PTP_STSR_OFF                0x708
#define PTP_STNSR_OFF               0x70C
#define PTP_STSUR_OFF               0x710
#define PTP_STNSUR_OFF              0x714
#define PTP_TSAR_OFF                0x718
#define PTP_TTSR_OFF                0x71C
#define PTP_TTNSR_OFF               0x720
#define PTP_STHWSR_OFF              0x724
#define PTP_TSSR_OFF                0x728
#define PTP_PPSCR_OFF               0x72C
#define PTP_AUX_NS_OFF              0x730
#define PTP_AUX_S_OFF               0x734
#define PTP_AV_CTRL_OFF             0x738
#define PTP_PPS_REGS_START_OFF      0x760
#define PTP_PPS_REGS_END_OFF        0x7B0

/* ---- DMA register offsets (region 1, 0x000..0xFFF) ---- */
#define DMA_BUS_MODE_OFF            0x000
#define DMA_TX_POLL_DEMAND_OFF      0x004
#define DMA_RX_POLL_DEMAND_OFF      0x008
#define DMA_RX_BASE_ADDR_OFF        0x00C
#define DMA_TX_BASE_ADDR_OFF        0x010
#define DMA_STATUS_OFF              0x014
#define DMA_OP_MODE_OFF             0x018
#define DMA_INTR_EN_OFF             0x01C
#define DMA_MISSED_FRAME_OFF        0x020
#define DMA_RX_INTR_WDT_OFF         0x024
#define DMA_AXI_BUS_MODE_OFF        0x028
#define DMA_AHB_AXI_STATUS_OFF      0x02C
#define DMA_CURR_TX_DESC_OFF        0x048
#define DMA_CURR_RX_DESC_OFF        0x04C
#define DMA_CURR_TX_BUF_OFF         0x050
#define DMA_CURR_RX_BUF_OFF         0x054
#define DMA_HW_FEATURE_OFF          0x058

/* ---- MAC_CONFIG bits ---- */
#define MAC_CFG_RE                  BIT(2)
#define MAC_CFG_TE                  BIT(3)
#define MAC_CFG_ACS                 BIT(7)
#define MAC_CFG_IPC                 BIT(10)
#define MAC_CFG_DM                  BIT(11)
#define MAC_CFG_LM                  BIT(12)
#define MAC_CFG_FES                 BIT(14)
#define MAC_CFG_PS                  BIT(15)
#define MAC_CFG_JE                  BIT(20)
#define MAC_CFG_JD                  BIT(22)
#define MAC_CFG_WD                  BIT(23)
#define MAC_CFG_TWOKPE              BIT(27)

/* ---- MAC_FRAME_FILTER bits ---- */
#define MAC_FF_PR                   BIT(0)
#define MAC_FF_HUC                  BIT(1)
#define MAC_FF_HMC                  BIT(2)
#define MAC_FF_DAIF                 BIT(3)
#define MAC_FF_PM                   BIT(4)
#define MAC_FF_DBF                  BIT(5)
#define MAC_FF_SAIF                 BIT(8)
#define MAC_FF_SAF                  BIT(9)
#define MAC_FF_HPF                  BIT(10)
#define MAC_FF_RA                   BIT(31)

/* ---- MAC_GMII_ADDR bits ---- */
#define MAC_GMII_GB                 BIT(0)
#define MAC_GMII_GW                 BIT(1)

/* ---- MAC_FLOW_CTRL bits ---- */
#define MAC_FC_FCB                  BIT(0)

/* ---- MAC_PMT_CSR bits ---- */
#define MAC_PMT_PWRDWN              BIT(0)
#define MAC_PMT_MGKPKTEN            BIT(1)
#define MAC_PMT_RWKPKTEN            BIT(2)
#define MAC_PMT_MGKPRCVD            BIT(5)
#define MAC_PMT_RWKPRCVD            BIT(6)
#define MAC_PMT_GLBLUCAST           BIT(9)
#define MAC_PMT_RWKPTR_SHIFT        24
#define MAC_PMT_RWKPTR_MASK         (0x1FU << 24)
#define MAC_PMT_RWKFILTRST          BIT(31)

/* ---- MAC_INT_STATUS / MAC_INT_MASK bits ---- */
#define MAC_INT_RGSMII              BIT(0)
#define MAC_INT_PMT                 BIT(3)
#define MAC_INT_TS                  BIT(9)
#define MAC_INT_LPI                 BIT(10)
#define MAC_INT_ALL                 (MAC_INT_RGSMII | MAC_INT_PMT | \
                                     MAC_INT_TS | MAC_INT_LPI)

/* ---- MAC_ADDRn_HI bits ---- */
#define MAC_ADDR_HI_AE              BIT(31)
#define MAC_ADDR_HI_SA              BIT(30)

/* ---- MAC_RGMII_STATUS bits ---- */
#define MAC_RGMII_LNKMOD            BIT(0)
#define MAC_RGMII_LNKSPEED_SHIFT    1
#define MAC_RGMII_LNKSTS            BIT(3)

/* ---- PTP_TSCR bits ---- */
#define PTP_TSCR_TSENA              BIT(0)
#define PTP_TSCR_TSCFUPDT           BIT(1)
#define PTP_TSCR_TSINIT             BIT(2)
#define PTP_TSCR_TSUPDT             BIT(3)
#define PTP_TSCR_TSTRIG             BIT(4)
#define PTP_TSCR_TSADDREG           BIT(5)
#define PTP_TSCR_TSENALL            BIT(8)
#define PTP_TSCR_TSCTRLSSR          BIT(9)
#define PTP_TSCR_TSVER2ENA          BIT(10)
#define PTP_TSCR_TSIPENA            BIT(11)
#define PTP_TSCR_TSIPV6ENA          BIT(12)
#define PTP_TSCR_TSIPV4ENA          BIT(13)
#define PTP_TSCR_TSEVNTENA          BIT(14)
#define PTP_TSCR_TSMSTRENA          BIT(15)
#define PTP_TSCR_TSENMACADDR        BIT(18)

/* ---- PTP_TSSR bits ---- */
#define PTP_TSSR_TSSOVF             BIT(0)
#define PTP_TSSR_TSTARGT            BIT(1)
#define PTP_TSSR_TSTRGTERR          BIT(3)

/* ---- DMA_BUS_MODE bits ---- */
#define DMA_BMR_SWR                 BIT(0)
#define DMA_BMR_ATDS                BIT(7)

/* ---- DMA_OP_MODE bits ---- */
#define DMA_OMR_SR                  BIT(1)
#define DMA_OMR_FUF                 BIT(6)
#define DMA_OMR_FEF                 BIT(7)
#define DMA_OMR_ST                  BIT(13)
#define DMA_OMR_FTF                 BIT(20)
#define DMA_OMR_RSF                 BIT(25)
#define DMA_OMR_DT                  BIT(26)

/* ---- DMA_STATUS / DMA_INTR_EN bits ---- */
#define DMA_ST_TI                   BIT(0)
#define DMA_ST_TPS                  BIT(1)
#define DMA_ST_TU                   BIT(2)
#define DMA_ST_TJT                  BIT(3)
#define DMA_ST_OVF                  BIT(4)
#define DMA_ST_UNF                  BIT(5)
#define DMA_ST_RI                   BIT(6)
#define DMA_ST_RU                   BIT(7)
#define DMA_ST_RPS                  BIT(8)
#define DMA_ST_RWT                  BIT(9)
#define DMA_ST_ETI                  BIT(10)
#define DMA_ST_FBI                  BIT(13)
#define DMA_ST_ERI                  BIT(14)
#define DMA_ST_AIS                  BIT(15)
#define DMA_ST_NIS                  BIT(16)
#define DMA_ST_RS_SHIFT             17
#define DMA_ST_TS_SHIFT             20
#define DMA_ST_GLI                  BIT(26)
#define DMA_ST_GPI                  BIT(28)
#define DMA_ST_TTI                  BIT(29)

#define DMA_ST_W1C_MASK             0x0001E7FFU
#define DMA_ST_NIS_SOURCES          (DMA_ST_TI | DMA_ST_TU | \
                                     DMA_ST_RI | DMA_ST_ERI)
#define DMA_ST_AIS_SOURCES          (DMA_ST_TPS | DMA_ST_TJT | DMA_ST_OVF | \
                                     DMA_ST_UNF | DMA_ST_RU | DMA_ST_RPS | \
                                     DMA_ST_RWT | DMA_ST_ETI | DMA_ST_FBI)

#define DMA_RS_STOPPED              0
#define DMA_RS_WAITING              3
#define DMA_RS_SUSPENDED            4

#define DMA_TS_STOPPED              0
#define DMA_TS_SUSPENDED            6

/* ---- Enhanced TX descriptor (ATDS=1) bits ---- */
#define TDES0_OWN                   BIT(31)
#define TDES0_IC                    BIT(30)
#define TDES0_LS                    BIT(29)
#define TDES0_FS                    BIT(28)
#define TDES0_DC                    BIT(27)
#define TDES0_DP                    BIT(26)
#define TDES0_TTSE                  BIT(25)
#define TDES0_CIC_SHIFT             22
#define TDES0_TER                   BIT(21)
#define TDES0_TCH                   BIT(20)
#define TDES0_TTSS                  BIT(17)
#define TDES0_ES                    BIT(15)
#define TDES0_JT                    BIT(14)

/* ---- Normal TX descriptor (ATDS=0) bits in TDES1 ---- */
#define N_TDES1_IC                  BIT(31)
#define N_TDES1_LS                  BIT(30)
#define N_TDES1_FS                  BIT(29)
#define N_TDES1_CIC_SHIFT           27
#define N_TDES1_DC                  BIT(26)
#define N_TDES1_TER                 BIT(25)
#define N_TDES1_TCH                 BIT(24)
#define N_TDES1_DP                  BIT(23)

/* ---- RX descriptor bits ---- */
#define RDES0_OWN                   BIT(31)
#define RDES0_AFM                   BIT(30)
#define RDES0_FL_SHIFT              16
#define RDES0_ES                    BIT(15)
#define RDES0_DE                    BIT(14)
#define RDES0_SAF                   BIT(13)
#define RDES0_VLAN                  BIT(10)
#define RDES0_FS                    BIT(9)
#define RDES0_LS                    BIT(8)
#define RDES0_TS_AVAIL              BIT(7)
#define RDES0_FT                    BIT(5)
#define RDES0_RWT                   BIT(4)
#define RDES0_CE                    BIT(1)
#define RDES0_ESA                   BIT(0)

/* Enhanced RDES1 (ATDS=1) */
#define RDES1_DIC                   BIT(31)
#define RDES1_RER                   BIT(15)
#define RDES1_RCH                   BIT(14)

/* Normal RDES1 (ATDS=0) */
#define N_RDES1_RER                 BIT(25)
#define N_RDES1_RCH                 BIT(24)

/* Enhanced RDES4 (extended status) */
#define RDES4_IP_TYPE_UDP           1
#define RDES4_IP_TYPE_TCP           2
#define RDES4_IP_TYPE_ICMP          3
#define RDES4_IP_HDR_ERR            BIT(3)
#define RDES4_IP_PAY_ERR            BIT(4)
#define RDES4_IPV4                  BIT(6)
#define RDES4_IPV6                  BIT(7)
#define RDES4_MSG_TYPE_SHIFT        8
#define RDES4_PTP_FRAME_ETH         BIT(12)
#define RDES4_PTP_VER2              BIT(13)

/* ---- HWFEATURE bits ---- */
#define HWF_MIISEL                  BIT(0)
#define HWF_GMIISEL                 BIT(1)
#define HWF_HDSEL                   BIT(2)
#define HWF_HASHSEL                 BIT(4)
#define HWF_ADDMACADRSEL            BIT(5)
#define HWF_SMASEL                  BIT(8)
#define HWF_RWKSEL                  BIT(9)
#define HWF_MGKSEL                  BIT(10)
#define HWF_TSVER2SEL               BIT(13)
#define HWF_EEESEL                  BIT(14)
#define HWF_TXCOESEL                BIT(16)
#define HWF_RXTYP2COE               BIT(18)
#define HWF_ENHDESSEL               BIT(24)
#define HWF_INTTSEN                 BIT(25)
#define HWF_FLEXIPPSEN              BIT(26)
#define HWF_SAVLANINS               BIT(27)
#define HWF_ACTPHYIF_SHIFT          28

#define ESP_EMAC_MAX_FRAME_LEN      16384
#define ESP_EMAC_MIN_FRAME_NO_FCS   60
#define ESP_EMAC_FCS_LEN            4
#define ESP_EMAC_VERSION            0x00000037U
#define ESP_EMAC_MAX_TX_DESCS_BATCH 256

#define ETH_P_PTP                   0x88F7U
#define PTP_EVENT_PORT              319
#define PTP_GENERAL_PORT            320

typedef struct EmacDesc {
    uint32_t w[8];
} EmacDesc;

static void esp_emac_update_irq(ESPEmacState *s);
static void esp_emac_rx_frame(ESPEmacState *s, const uint8_t *buf, size_t len,
                              bool has_fcs);

static inline bool esp_emac_is_enhanced_desc(const ESPEmacState *s)
{
    return (s->dma_bus_mode & DMA_BMR_ATDS) != 0;
}

static inline uint32_t esp_emac_desc_stride(const ESPEmacState *s)
{
    uint32_t base = esp_emac_is_enhanced_desc(s) ? 32 : 16;
    uint32_t dsl = extract32(s->dma_bus_mode, 2, 5);
    return base + dsl * 4;
}

static inline bool esp_emac_phy_is_gbe(const ESPEmacState *s)
{
    return s->support_1000m && s->phy_intf_sel == ESP_EMAC_PHY_INTF_RGMII;
}

static inline bool esp_emac_phy_link_up(const ESPEmacState *s)
{
    if (s->phy_regs[MII_BMCR] & MII_BMCR_PDOWN) {
        return false;
    }
    if (s->phy_regs[MII_BMCR] & MII_BMCR_LOOPBACK) {
        return true;
    }
    if (!s->nic) {
        return true;
    }
    return !qemu_get_queue(s->nic)->link_down;
}

static inline bool esp_emac_is_loopback(const ESPEmacState *s)
{
    return (s->mac_config & MAC_CFG_LM) ||
           (s->phy_regs[MII_BMCR] & MII_BMCR_LOOPBACK);
}

static void esp_emac_sync_rgmii_status(ESPEmacState *s, bool notify)
{
    uint32_t old_sts = s->mac_rgmii_status;
    uint32_t sts = 0;
    bool link = esp_emac_phy_link_up(s);
    bool gbe = esp_emac_phy_is_gbe(s);
    uint16_t bmcr = s->phy_regs[MII_BMCR];

    if (link) {
        sts |= MAC_RGMII_LNKSTS;
    }

    if (bmcr & MII_BMCR_AUTOEN) {
        sts |= MAC_RGMII_LNKMOD; /* Full duplex */
        sts |= (gbe ? 2U : 1U) << MAC_RGMII_LNKSPEED_SHIFT;
    } else {
        if (bmcr & MII_BMCR_FD) {
            sts |= MAC_RGMII_LNKMOD;
        }
        if (gbe && (bmcr & MII_BMCR_SPEED1000)) {
            sts |= 2U << MAC_RGMII_LNKSPEED_SHIFT;
        } else if (bmcr & MII_BMCR_SPEED100) {
            sts |= 1U << MAC_RGMII_LNKSPEED_SHIFT;
        }
    }

    s->mac_rgmii_status = sts;
    if (notify && ((old_sts ^ sts) & MAC_RGMII_LNKSTS)) {
        s->mac_int_status |= MAC_INT_RGSMII;
        esp_emac_update_irq(s);
    }
}

static void esp_emac_phy_refresh_caps(ESPEmacState *s)
{
    bool gbe = esp_emac_phy_is_gbe(s);
    bool link = esp_emac_phy_link_up(s);
    uint16_t bmsr = MII_BMSR_100TX_FD | MII_BMSR_100TX_HD |
                    MII_BMSR_10T_FD | MII_BMSR_10T_HD |
                    MII_BMSR_AUTONEG | MII_BMSR_EXTCAP;

    if (gbe) {
        bmsr |= MII_BMSR_EXTSTAT;
        s->phy_regs[MII_EXTSTAT] = MII_EXTSTAT_1000T_FD | MII_EXTSTAT_1000T_HD;
        s->phy_regs[MII_STAT1000] = MII_STAT1000_LOK | MII_STAT1000_ROK |
                                    MII_STAT1000_FULL | MII_STAT1000_HALF;
    } else {
        s->phy_regs[MII_EXTSTAT] = 0;
        s->phy_regs[MII_STAT1000] = 0;
    }

    if (link) {
        bmsr |= MII_BMSR_LINK_ST;
        if (s->phy_regs[MII_BMCR] & MII_BMCR_AUTOEN) {
            bmsr |= MII_BMSR_AN_COMP;
        }
    }
    s->phy_regs[MII_BMSR] = bmsr;
    esp_emac_sync_rgmii_status(s, false);
}

static void esp_emac_phy_reset(ESPEmacState *s)
{
    bool gbe = esp_emac_phy_is_gbe(s);

    memset(s->phy_regs, 0, sizeof(s->phy_regs));
    s->phy_regs[MII_BMCR] = MII_BMCR_AUTOEN | MII_BMCR_FD |
                            (gbe ? MII_BMCR_SPEED1000 : MII_BMCR_SPEED100);
    s->phy_regs[MII_PHYID1] = s->phy_id1;
    s->phy_regs[MII_PHYID2] = s->phy_id2;
    s->phy_regs[MII_ANAR] = MII_ANAR_TXFD | MII_ANAR_TX |
                            MII_ANAR_10FD | MII_ANAR_10 | MII_ANAR_CSMACD;
    s->phy_regs[MII_ANLPAR] = MII_ANLPAR_ACK | MII_ANLPAR_PAUSE |
                              MII_ANLPAR_TXFD | MII_ANLPAR_TX |
                              MII_ANLPAR_10FD | MII_ANLPAR_10 |
                              MII_ANLPAR_CSMACD;
    s->phy_regs[MII_ANER] = MII_ANER_NWAY;
    if (gbe) {
        s->phy_regs[MII_CTRL1000] = MII_CTRL1000_FULL | MII_CTRL1000_HALF;
    }
    s->phy_mmd_devad = 0;
    s->phy_mmd_addr = 0;
    s->phy_mmd_data = 0;
    esp_emac_phy_refresh_caps(s);
}

static uint16_t esp_emac_phy_read(ESPEmacState *s, uint8_t addr, uint8_t reg)
{
    if (addr != s->phy_addr || reg >= ESP_EMAC_PHY_REG_COUNT) {
        return 0xFFFF;
    }
    esp_emac_phy_refresh_caps(s);
    if (reg == MII_MDDAADR) {
        uint8_t func = (s->phy_regs[MII_MDDACR] >> 14) & 0x3;
        return (func == 0) ? s->phy_mmd_addr : s->phy_mmd_data;
    }
    return s->phy_regs[reg];
}

static void esp_emac_phy_write(ESPEmacState *s, uint8_t addr, uint8_t reg,
                               uint16_t val)
{
    if (addr != s->phy_addr || reg >= ESP_EMAC_PHY_REG_COUNT) {
        return;
    }

    switch (reg) {
    case MII_BMCR:
        if (val & MII_BMCR_RESET) {
            esp_emac_phy_reset(s);
            return;
        }
        s->phy_regs[MII_BMCR] = val & ~MII_BMCR_ANRESTART;
        esp_emac_phy_refresh_caps(s);
        break;
    case MII_BMSR:
    case MII_PHYID1:
    case MII_PHYID2:
    case MII_ANLPAR:
    case MII_ANER:
    case MII_STAT1000:
    case MII_EXTSTAT:
        /* Read-only status/ID registers */
        break;
    case MII_CTRL1000:
        if (esp_emac_phy_is_gbe(s)) {
            s->phy_regs[MII_CTRL1000] = val;
        }
        break;
    case MII_MDDACR:
        s->phy_regs[MII_MDDACR] = val;
        s->phy_mmd_devad = val & 0x1F;
        break;
    case MII_MDDAADR: {
        uint8_t func = (s->phy_regs[MII_MDDACR] >> 14) & 0x3;
        if (func == 0) {
            s->phy_mmd_addr = val;
        } else {
            s->phy_mmd_data = val;
            if (func == 2 || func == 3) {
                s->phy_mmd_addr++;
            }
        }
        s->phy_regs[MII_MDDAADR] = val;
        break;
    }
    default:
        s->phy_regs[reg] = val;
        break;
    }
}

/* ---- IEEE 1588v2 PTP clock helpers ---- */

static double esp_emac_ptp_rate(const ESPEmacState *s)
{
    if (!s->support_ptp || !(s->ptp_tscr & PTP_TSCR_TSENA)) {
        return 0.0;
    }
    uint32_t ssinc = s->ptp_ssir & 0xFF;
    if (ssinc == 0 || s->ptp_clk_hz == 0) {
        return 1.0;
    }

    double inc_ns;
    if (s->ptp_tscr & PTP_TSCR_TSCTRLSSR) {
        inc_ns = (double)ssinc;
    } else {
        inc_ns = (double)ssinc * 1.0e9 / (double)(1ULL << 31);
    }

    if (s->ptp_tscr & PTP_TSCR_TSCFUPDT) {
        if (s->ptp_tsar == 0) {
            return 0.0;
        }
        double ticks_per_sec = ((double)s->ptp_tsar / (double)(1ULL << 32)) *
                               (double)s->ptp_clk_hz;
        return ticks_per_sec * inc_ns / 1.0e9;
    }
    return ((double)s->ptp_clk_hz * inc_ns) / 1.0e9;
}

static uint64_t esp_emac_ptp_now_ns(ESPEmacState *s)
{
    if (!s->support_ptp || !(s->ptp_tscr & PTP_TSCR_TSENA)) {
        return s->ptp_base_ns;
    }
    int64_t now_vns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    int64_t dv = now_vns - s->ptp_base_vns;
    if (dv <= 0) {
        return s->ptp_base_ns;
    }
    double rate = esp_emac_ptp_rate(s);
    uint64_t delta_ns = (uint64_t)((double)dv * rate);
    return s->ptp_base_ns + delta_ns;
}

static void esp_emac_ptp_sync(ESPEmacState *s)
{
    int64_t now_vns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->ptp_base_ns = esp_emac_ptp_now_ns(s);
    s->ptp_base_vns = now_vns;
}

static uint32_t esp_emac_ptp_ns_to_subsec(const ESPEmacState *s, uint32_t ns)
{
    if (s->ptp_tscr & PTP_TSCR_TSCTRLSSR) {
        return ns;
    }
    return (uint32_t)(((uint64_t)ns << 31) / 1000000000ULL);
}

static uint32_t esp_emac_ptp_subsec_to_ns(const ESPEmacState *s,
                                          uint32_t subsec)
{
    if (s->ptp_tscr & PTP_TSCR_TSCTRLSSR) {
        return subsec;
    }
    return (uint32_t)(((uint64_t)subsec * 1000000000ULL) >> 31);
}

static void esp_emac_ptp_rearm_timer(ESPEmacState *s)
{
    timer_del(&s->ptp_timer);
    if (!s->support_ptp ||
        !(s->ptp_tscr & PTP_TSCR_TSENA) ||
        !(s->ptp_tscr & PTP_TSCR_TSTRIG)) {
        return;
    }

    uint64_t cur_ns = esp_emac_ptp_now_ns(s);
    uint64_t target_ns = (uint64_t)s->ptp_ttsr * 1000000000ULL +
        esp_emac_ptp_subsec_to_ns(s, s->ptp_ttnsr & 0x7FFFFFFFU);

    if (target_ns <= cur_ns) {
        s->ptp_tscr &= ~PTP_TSCR_TSTRIG;
        s->ptp_tssr |= PTP_TSSR_TSTARGT;
        s->mac_int_status |= MAC_INT_TS;
        esp_emac_update_irq(s);
        return;
    }

    double rate = esp_emac_ptp_rate(s);
    if (rate <= 0.0) {
        return;
    }
    int64_t delta_vns = (int64_t)((double)(target_ns - cur_ns) / rate);
    if (delta_vns < 1) {
        delta_vns = 1;
    }
    timer_mod(&s->ptp_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + delta_vns);
}

static void esp_emac_ptp_timer_cb(void *opaque)
{
    ESPEmacState *s = ESP_EMAC(opaque);

    if (!(s->ptp_tscr & PTP_TSCR_TSTRIG)) {
        return;
    }
    s->ptp_tscr &= ~PTP_TSCR_TSTRIG;
    s->ptp_tssr |= PTP_TSSR_TSTARGT;
    s->mac_int_status |= MAC_INT_TS;
    esp_emac_update_irq(s);
}

/* ---- Interrupt status & IRQ aggregation ---- */

static void esp_emac_update_irq(ESPEmacState *s)
{
    uint32_t mac_unmasked = (s->mac_int_status & ~s->mac_int_mask) &
                            MAC_INT_ALL;

    /* Reflect MAC interrupt sources into read-only DMA_STATUS bits */
    s->dma_status &= ~(DMA_ST_GLI | DMA_ST_GPI | DMA_ST_TTI);
    if (mac_unmasked & MAC_INT_RGSMII) {
        s->dma_status |= DMA_ST_GLI;
    }
    if (mac_unmasked & MAC_INT_PMT) {
        s->dma_status |= DMA_ST_GPI;
    }
    if (mac_unmasked & MAC_INT_TS) {
        s->dma_status |= DMA_ST_TTI;
    }

    /* Update sticky NIS / AIS summary bits */
    if (s->dma_status & s->dma_intr_en & DMA_ST_NIS_SOURCES) {
        s->dma_status |= DMA_ST_NIS;
    } else {
        s->dma_status &= ~DMA_ST_NIS;
    }

    if (s->dma_status & s->dma_intr_en & DMA_ST_AIS_SOURCES) {
        s->dma_status |= DMA_ST_AIS;
    } else {
        s->dma_status &= ~DMA_ST_AIS;
    }

    bool dma_irq = ((s->dma_status & DMA_ST_NIS) &&
                    (s->dma_intr_en & DMA_ST_NIS)) ||
                   ((s->dma_status & DMA_ST_AIS) &&
                    (s->dma_intr_en & DMA_ST_AIS));

    qemu_set_irq(s->irq, (dma_irq || mac_unmasked != 0) ? 1 : 0);
}

static void esp_emac_set_rx_state(ESPEmacState *s, uint32_t state)
{
    s->dma_status = deposit32(s->dma_status, DMA_ST_RS_SHIFT, 3, state);
}

static void esp_emac_set_tx_state(ESPEmacState *s, uint32_t state)
{
    s->dma_status = deposit32(s->dma_status, DMA_ST_TS_SHIFT, 3, state);
}

/* ---- Descriptor memory helpers ---- */

static int esp_emac_read_desc(const ESPEmacState *s, uint32_t addr,
                              EmacDesc *desc)
{
    size_t sz = esp_emac_is_enhanced_desc(s) ? 32 : 16;
    memset(desc, 0, sizeof(*desc));
    if (dma_memory_read(&address_space_memory, addr, desc->w, sz,
                        MEMTXATTRS_UNSPECIFIED) != MEMTX_OK) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "esp_emac: failed to read descriptor at 0x%08x\n", addr);
        return -1;
    }
    for (size_t i = 0; i < sz / 4; i++) {
        desc->w[i] = le32_to_cpu(desc->w[i]);
    }
    return 0;
}

static int esp_emac_write_desc(const ESPEmacState *s, uint32_t addr,
                               const EmacDesc *desc)
{
    size_t sz = esp_emac_is_enhanced_desc(s) ? 32 : 16;
    uint32_t raw[8];
    for (size_t i = 0; i < sz / 4; i++) {
        raw[i] = cpu_to_le32(desc->w[i]);
    }
    if (dma_memory_write(&address_space_memory, addr, raw, sz,
                         MEMTXATTRS_UNSPECIFIED) != MEMTX_OK) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "esp_emac: failed to write descriptor at 0x%08x\n", addr);
        return -1;
    }
    return 0;
}

static uint32_t esp_emac_next_desc_addr(const ESPEmacState *s, uint32_t cur,
                                        uint32_t base, uint32_t buf2_next,
                                        bool chained, bool end_of_ring)
{
    if (end_of_ring) {
        return base;
    }
    if (chained) {
        return buf2_next & ~3U;
    }
    return cur + esp_emac_desc_stride(s);
}

/* ---- MAC address filtering & PMT Magic Packet ---- */

static void esp_emac_get_mac_addr0(const ESPEmacState *s, uint8_t mac[6])
{
    mac[0] = s->mac_addr0_lo & 0xFF;
    mac[1] = (s->mac_addr0_lo >> 8) & 0xFF;
    mac[2] = (s->mac_addr0_lo >> 16) & 0xFF;
    mac[3] = (s->mac_addr0_lo >> 24) & 0xFF;
    mac[4] = s->mac_addr0_hi & 0xFF;
    mac[5] = (s->mac_addr0_hi >> 8) & 0xFF;
}

static bool esp_emac_match_addr_reg(const uint8_t addr[6], uint32_t hi,
                                    uint32_t lo, uint8_t mask_bytes)
{
    uint8_t ref[6] = {
        lo & 0xFF,
        (lo >> 8) & 0xFF,
        (lo >> 16) & 0xFF,
        (lo >> 24) & 0xFF,
        hi & 0xFF,
        (hi >> 8) & 0xFF,
    };
    for (int i = 0; i < 6; i++) {
        if ((mask_bytes & BIT(i)) == 0 && addr[i] != ref[i]) {
            return false;
        }
    }
    return true;
}

static uint8_t esp_emac_addr_hash(const uint8_t addr[6])
{
    uint32_t crc = ~crc32(0, addr, 6);
    uint8_t idx = 0;
    for (int i = 0; i < 6; i++) {
        if (crc & BIT(i)) {
            idx |= BIT(5 - i);
        }
    }
    return idx;
}

static bool esp_emac_hash_match(const ESPEmacState *s, const uint8_t addr[6])
{
    uint8_t bit = esp_emac_addr_hash(addr);
    if (bit < 32) {
        return (s->mac_hash_low & BIT(bit)) != 0;
    }
    return (s->mac_hash_high & BIT(bit - 32)) != 0;
}

static bool esp_emac_is_magic_packet(const ESPEmacState *s,
                                     const uint8_t *buf, size_t len)
{
    uint8_t mac0[6];
    esp_emac_get_mac_addr0(s, mac0);

    if (len < 6 + 16 * 6) {
        return false;
    }
    for (size_t i = 0; i + 6 + 16 * 6 <= len; i++) {
        bool sync_ok = true;
        for (size_t k = 0; k < 6; k++) {
            if (buf[i + k] != 0xFF) {
                sync_ok = false;
                break;
            }
        }
        if (!sync_ok) {
            continue;
        }
        bool rep_ok = true;
        for (size_t r = 0; r < 16; r++) {
            if (memcmp(buf + i + 6 + r * 6, mac0, 6) != 0) {
                rep_ok = false;
                break;
            }
        }
        if (rep_ok) {
            return true;
        }
    }
    return false;
}

static bool esp_emac_filter_frame(const ESPEmacState *s, const uint8_t *buf,
                                  size_t len, bool *da_fail, bool *sa_fail)
{
    *da_fail = false;
    *sa_fail = false;

    if (len < 14) {
        return false;
    }

    const uint8_t *da = buf;
    const uint8_t *sa = buf + 6;
    uint32_t ff = s->mac_frame_filter;

    if (ff & MAC_FF_PR) {
        return true;
    }

    bool is_bcast = (memcmp(da, "\xff\xff\xff\xff\xff\xff", 6) == 0);
    bool is_mcast = !is_bcast && ((da[0] & 0x01) != 0);
    bool da_match = false;

    if (is_bcast) {
        da_match = !(ff & MAC_FF_DBF);
    } else {
        if (is_mcast && (ff & MAC_FF_PM)) {
            da_match = true;
        }
        if (!da_match && ((is_mcast && (ff & MAC_FF_HMC)) ||
                          (!is_mcast && (ff & MAC_FF_HUC)))) {
            da_match = esp_emac_hash_match(s, da);
        }
        if (!da_match &&
            (!is_mcast || !(ff & MAC_FF_HMC) || (ff & MAC_FF_HPF))) {
            if (esp_emac_match_addr_reg(da, s->mac_addr0_hi,
                                        s->mac_addr0_lo, 0)) {
                da_match = true;
            }
            for (unsigned i = 0; i < s->max_mac_addrs && !da_match; i++) {
                uint32_t hi = s->mac_addr_hi[i];
                if ((hi & MAC_ADDR_HI_AE) && !(hi & MAC_ADDR_HI_SA)) {
                    uint8_t mbc = extract32(hi, 24, 6);
                    if (esp_emac_match_addr_reg(da, hi,
                                                s->mac_addr_lo[i], mbc)) {
                        da_match = true;
                    }
                }
            }
        }
        if (ff & MAC_FF_DAIF) {
            da_match = !da_match;
        }
    }

    bool has_sa_filter = false;
    bool sa_match = false;
    for (unsigned i = 0; i < s->max_mac_addrs; i++) {
        uint32_t hi = s->mac_addr_hi[i];
        if ((hi & MAC_ADDR_HI_AE) && (hi & MAC_ADDR_HI_SA)) {
            has_sa_filter = true;
            uint8_t mbc = extract32(hi, 24, 6);
            if (esp_emac_match_addr_reg(sa, hi, s->mac_addr_lo[i], mbc)) {
                sa_match = true;
                break;
            }
        }
    }
    if (has_sa_filter && (ff & MAC_FF_SAIF)) {
        sa_match = !sa_match;
    }

    *da_fail = !da_match;
    *sa_fail = has_sa_filter ? !sa_match : false;

    if (ff & MAC_FF_RA) {
        return true;
    }
    if (*da_fail) {
        return false;
    }
    if ((ff & MAC_FF_SAF) && *sa_fail) {
        return false;
    }
    return true;
}

/* ---- PTP frame classification for RX timestamping ---- */

static bool esp_emac_should_ts_rx(const ESPEmacState *s, const uint8_t *buf,
                                  size_t len, uint32_t *rdes4_ptp)
{
    *rdes4_ptp = 0;
    if (!s->support_ptp || !(s->ptp_tscr & PTP_TSCR_TSENA)) {
        return false;
    }
    if (len < 14) {
        return false;
    }

    size_t off = 12;
    uint16_t etype = lduw_be_p(buf + off);
    off += 2;
    if (etype == ETH_P_VLAN && len >= off + 4) {
        etype = lduw_be_p(buf + off + 2);
        off += 4;
    }

    bool matched = false;
    uint8_t msg_type = 0;
    uint8_t ptp_ver = 2;
    bool over_eth = false;

    if (etype == ETH_P_PTP && (s->ptp_tscr & PTP_TSCR_TSIPENA)) {
        matched = true;
        over_eth = true;
        if (len >= off + 2) {
            msg_type = buf[off] & 0x0F;
            ptp_ver = buf[off + 1] & 0x0F;
        }
    } else if (etype == ETH_P_IP && (s->ptp_tscr & PTP_TSCR_TSIPV4ENA) &&
               len >= off + 20) {
        uint8_t ihl = (buf[off] & 0x0F) * 4;
        uint8_t proto = buf[off + 9];
        if (proto == IP_PROTO_UDP && ihl >= 20 && len >= off + ihl + 8) {
            uint16_t dport = lduw_be_p(buf + off + ihl + 2);
            if (dport == PTP_EVENT_PORT || dport == PTP_GENERAL_PORT) {
                matched = true;
                size_t ptp_off = off + ihl + 8;
                if (len >= ptp_off + 2) {
                    msg_type = buf[ptp_off] & 0x0F;
                    ptp_ver = buf[ptp_off + 1] & 0x0F;
                }
            }
        }
    } else if (etype == ETH_P_IPV6 && (s->ptp_tscr & PTP_TSCR_TSIPV6ENA) &&
               len >= off + 48) {
        uint8_t nh = buf[off + 6];
        if (nh == IP_PROTO_UDP) {
            uint16_t dport = lduw_be_p(buf + off + 40 + 2);
            if (dport == PTP_EVENT_PORT || dport == PTP_GENERAL_PORT) {
                matched = true;
                size_t ptp_off = off + 48;
                if (len >= ptp_off + 2) {
                    msg_type = buf[ptp_off] & 0x0F;
                    ptp_ver = buf[ptp_off + 1] & 0x0F;
                }
            }
        }
    }

    if (matched) {
        if ((s->ptp_tscr & PTP_TSCR_TSEVNTENA) && msg_type > 3) {
            matched = false;
        }
        if (matched) {
            /* Map IEEE 1588v2 msgType to DWMAC RDES4 MessageType field */
            uint32_t rdes4_mt = 0;
            switch (msg_type) {
            case 0x0: /* Sync */
                rdes4_mt = 1;
                break;
            case 0x8: /* Follow_Up */
                rdes4_mt = 2;
                break;
            case 0x1: /* Delay_Req */
                rdes4_mt = 3;
                break;
            case 0x9: /* Delay_Resp */
                rdes4_mt = 4;
                break;
            case 0x2: /* Pdelay_Req */
                rdes4_mt = 5;
                break;
            case 0x3: /* Pdelay_Resp */
                rdes4_mt = 6;
                break;
            case 0xA: /* Pdelay_Resp_Follow_Up */
                rdes4_mt = 7;
                break;
            case 0xB: /* Announce */
                rdes4_mt = 8;
                break;
            default:
                rdes4_mt = 0;
                break;
            }
            *rdes4_ptp = (rdes4_mt << RDES4_MSG_TYPE_SHIFT) |
                         (over_eth ? RDES4_PTP_FRAME_ETH : 0) |
                         ((ptp_ver == 2) ? RDES4_PTP_VER2 : 0);
            return true;
        }
    }

    return (s->ptp_tscr & PTP_TSCR_TSENALL) != 0;
}

/* ---- RX checksum / L3-L4 classification for RDES4 ---- */

static uint32_t esp_emac_rx_ip_status(const uint8_t *buf, size_t len)
{
    if (len < 14) {
        return 0;
    }
    size_t off = 12;
    uint16_t etype = lduw_be_p(buf + off);
    off += 2;
    if (etype == ETH_P_VLAN && len >= off + 4) {
        etype = lduw_be_p(buf + off + 2);
        off += 4;
    }

    uint32_t rdes4 = 0;
    if (etype == ETH_P_IP && len >= off + 20) {
        rdes4 |= RDES4_IPV4;
        uint8_t proto = buf[off + 9];
        if (proto == IP_PROTO_UDP) {
            rdes4 |= RDES4_IP_TYPE_UDP;
        } else if (proto == IP_PROTO_TCP) {
            rdes4 |= RDES4_IP_TYPE_TCP;
        } else if (proto == 1) { /* ICMP */
            rdes4 |= RDES4_IP_TYPE_ICMP;
        }
    } else if (etype == ETH_P_IPV6 && len >= off + 40) {
        rdes4 |= RDES4_IPV6;
        uint8_t nh = buf[off + 6];
        if (nh == IP_PROTO_UDP) {
            rdes4 |= RDES4_IP_TYPE_UDP;
        } else if (nh == IP_PROTO_TCP) {
            rdes4 |= RDES4_IP_TYPE_TCP;
        } else if (nh == 58) { /* ICMPv6 */
            rdes4 |= RDES4_IP_TYPE_ICMP;
        }
    }
    return rdes4;
}

/* ---- RX path ---- */

static void esp_emac_inc_missed(ESPEmacState *s)
{
    uint32_t cnt = s->dma_missed_frame & 0xFFFFU;
    if (cnt == 0xFFFFU) {
        s->dma_missed_frame = (s->dma_missed_frame & ~0xFFFFU) | BIT(16);
    } else {
        s->dma_missed_frame = (s->dma_missed_frame & ~0xFFFFU) | (cnt + 1);
    }
}

static void esp_emac_rx_frame(ESPEmacState *s, const uint8_t *buf, size_t len,
                              bool has_fcs)
{
    if (!(s->mac_config & MAC_CFG_RE)) {
        return;
    }

    /* Handle PMT power-down mode (Wake-on-LAN) */
    if (s->mac_pmt_csr & MAC_PMT_PWRDWN) {
        if ((s->mac_pmt_csr & MAC_PMT_MGKPKTEN) &&
            esp_emac_is_magic_packet(s, buf, len)) {
            s->mac_pmt_csr &= ~MAC_PMT_PWRDWN;
            s->mac_pmt_csr |= MAC_PMT_MGKPRCVD;
            s->mac_int_status |= MAC_INT_PMT;
            esp_emac_update_irq(s);
        }
        return;
    }

    if (!(s->dma_op_mode & DMA_OMR_SR)) {
        return;
    }

    uint8_t frame[ESP_EMAC_MAX_FRAME_LEN];
    size_t wire_len;
    bool crc_err = false;

    if (has_fcs) {
        if (len == 0 || len > sizeof(frame)) {
            return;
        }
        memcpy(frame, buf, len);
        wire_len = len;
        if (wire_len < ESP_EMAC_MIN_FRAME_NO_FCS + ESP_EMAC_FCS_LEN) {
            if (!(s->dma_op_mode & DMA_OMR_FUF)) {
                crc_err = true;
            }
        } else {
            uint32_t calc = crc32(0, frame, wire_len - ESP_EMAC_FCS_LEN);
            uint32_t recv = ldl_le_p(frame + wire_len - ESP_EMAC_FCS_LEN);
            if (calc != recv) {
                crc_err = true;
            }
        }
    } else {
        size_t body_len = len;
        if (body_len > sizeof(frame) - ESP_EMAC_FCS_LEN) {
            body_len = sizeof(frame) - ESP_EMAC_FCS_LEN;
        }
        memcpy(frame, buf, body_len);
        if (body_len < ESP_EMAC_MIN_FRAME_NO_FCS) {
            memset(frame + body_len, 0, ESP_EMAC_MIN_FRAME_NO_FCS - body_len);
            body_len = ESP_EMAC_MIN_FRAME_NO_FCS;
        }
        uint32_t fcs = crc32(0, frame, body_len);
        stl_le_p(frame + body_len, fcs);
        wire_len = body_len + ESP_EMAC_FCS_LEN;
    }

    /* Watchdog length cutoff */
    size_t max_rx = (s->mac_config & MAC_CFG_WD) ? 16383 :
                    (s->mac_config & MAC_CFG_JE) ? 10240 : 2048;
    bool rwt_err = false;
    if (wire_len > max_rx) {
        wire_len = max_rx;
        rwt_err = true;
    }

    /* Address filter */
    bool da_fail = false;
    bool sa_fail = false;
    if (!esp_emac_filter_frame(s, frame, wire_len, &da_fail, &sa_fail)) {
        return;
    }

    /*
     * In Store-and-Forward mode without Forward Error Frames (FEF), drop
     * CRC/watchdog-erroneous frames before writing descriptors. In threshold
     * mode (RSF=0, used by ESP32-P4/S31), deliver with CE/ES set in RDES0 so
     * the driver flushes the erroneous frame just like real hardware.
     */
    if ((crc_err || rwt_err) &&
        (s->dma_op_mode & DMA_OMR_RSF) && !(s->dma_op_mode & DMA_OMR_FEF)) {
        return;
    }

    if (s->dma_curr_rx_desc == 0) {
        s->dma_curr_rx_desc = s->dma_rx_base_addr & ~3U;
    }
    if (s->dma_curr_rx_desc == 0) {
        return;
    }

    /* Capture PTP timestamp & extended status */
    uint32_t rdes4_ptp = 0;
    bool ts_avail = !crc_err && esp_emac_should_ts_rx(s, frame, wire_len,
                                                      &rdes4_ptp);
    uint64_t ts_ns = ts_avail ? esp_emac_ptp_now_ns(s) : 0;
    uint32_t rdes4 = rdes4_ptp;
    if (s->mac_config & MAC_CFG_IPC) {
        rdes4 |= esp_emac_rx_ip_status(frame, wire_len);
    }

    uint16_t ethertype = (wire_len >= 14) ? lduw_be_p(frame + 12) : 0;
    bool is_eth_frame = (ethertype > 0x05DC);
    bool is_vlan = (ethertype == ETH_P_VLAN);

    /* Optionally strip pad/FCS if MAC_CONFIG.ACS is set and IEEE 802.3 len */
    size_t deliver_len = wire_len;
    if ((s->mac_config & MAC_CFG_ACS) && !is_eth_frame &&
        ethertype <= 1500 && deliver_len >= 14 + (size_t)ethertype + 4) {
        deliver_len = 14 + ethertype;
    }

    bool enhanced = esp_emac_is_enhanced_desc(s);
    uint32_t desc_addr = s->dma_curr_rx_desc;
    EmacDesc desc;

    if (esp_emac_read_desc(s, desc_addr, &desc) < 0) {
        s->dma_status |= DMA_ST_FBI;
        esp_emac_set_rx_state(s, DMA_RS_STOPPED);
        esp_emac_update_irq(s);
        return;
    }

    if (!(desc.w[0] & RDES0_OWN)) {
        s->dma_status |= DMA_ST_RU;
        esp_emac_inc_missed(s);
        esp_emac_set_rx_state(s, DMA_RS_SUSPENDED);
        esp_emac_update_irq(s);
        return;
    }

    size_t offset = 0;
    bool first = true;
    bool dic = false;

    while (offset < deliver_len) {
        uint32_t rdes1 = desc.w[1];
        uint32_t rbs1 = enhanced ? extract32(rdes1, 0, 13)
                                 : extract32(rdes1, 0, 11);
        uint32_t rbs2 = enhanced ? extract32(rdes1, 16, 13)
                                 : extract32(rdes1, 11, 11);
        bool rch = enhanced ? ((rdes1 & RDES1_RCH) != 0)
                            : ((rdes1 & N_RDES1_RCH) != 0);
        bool rer = enhanced ? ((rdes1 & RDES1_RER) != 0)
                            : ((rdes1 & N_RDES1_RER) != 0);
        dic = (rdes1 & RDES1_DIC) != 0;

        /* Copy into Buffer 1 */
        size_t chunk1 = MIN(deliver_len - offset, (size_t)rbs1);
        if (chunk1 > 0) {
            s->dma_curr_rx_buf = desc.w[2];
            if (dma_memory_write(&address_space_memory, desc.w[2],
                                 frame + offset, chunk1,
                                 MEMTXATTRS_UNSPECIFIED) != MEMTX_OK) {
                s->dma_status |= DMA_ST_FBI;
                esp_emac_set_rx_state(s, DMA_RS_STOPPED);
                esp_emac_update_irq(s);
                return;
            }
            offset += chunk1;
        }

        /* Copy into Buffer 2 if unchained */
        if (!rch && offset < deliver_len && rbs2 > 0) {
            size_t chunk2 = MIN(deliver_len - offset, (size_t)rbs2);
            s->dma_curr_rx_buf = desc.w[3];
            if (dma_memory_write(&address_space_memory, desc.w[3],
                                 frame + offset, chunk2,
                                 MEMTXATTRS_UNSPECIFIED) != MEMTX_OK) {
                s->dma_status |= DMA_ST_FBI;
                esp_emac_set_rx_state(s, DMA_RS_STOPPED);
                esp_emac_update_irq(s);
                return;
            }
            offset += chunk2;
        }

        uint32_t next_addr = esp_emac_next_desc_addr(s, desc_addr,
                                                     s->dma_rx_base_addr & ~3U,
                                                     desc.w[3], rch, rer);

        uint32_t rdes0 = 0;
        if (first) {
            rdes0 |= RDES0_FS;
            first = false;
        }

        bool last = (offset >= deliver_len);
        bool desc_err = false;
        EmacDesc next_desc;

        if (!last) {
            /* Peek next descriptor before closing current one */
            if (esp_emac_read_desc(s, next_addr, &next_desc) < 0 ||
                !(next_desc.w[0] & RDES0_OWN)) {
                /* Out of RX descriptors mid-frame: flag Descriptor Error */
                last = true;
                desc_err = true;
            }
        }

        if (last) {
            rdes0 |= RDES0_LS;
            rdes0 |= ((uint32_t)offset & 0x3FFFU) << RDES0_FL_SHIFT;
            if (is_eth_frame) {
                rdes0 |= RDES0_FT;
            }
            if (is_vlan) {
                rdes0 |= RDES0_VLAN;
            }
            if (da_fail) {
                rdes0 |= RDES0_AFM;
            }
            if (sa_fail) {
                rdes0 |= RDES0_SAF;
            }
            if (crc_err) {
                rdes0 |= RDES0_CE | RDES0_ES;
            }
            if (rwt_err) {
                rdes0 |= RDES0_RWT | RDES0_ES;
            }
            if (desc_err) {
                rdes0 |= RDES0_DE | RDES0_ES;
            }
            if (enhanced) {
                if (rdes4 != 0 || ts_avail) {
                    rdes0 |= RDES0_ESA;
                    desc.w[4] = rdes4;
                } else {
                    desc.w[4] = 0;
                }
                if (ts_avail && !desc_err) {
                    uint32_t sec = (uint32_t)(ts_ns / 1000000000ULL);
                    uint32_t sub = esp_emac_ptp_ns_to_subsec(
                                       s, (uint32_t)(ts_ns % 1000000000ULL));
                    rdes0 |= RDES0_TS_AVAIL;
                    desc.w[6] = sub;
                    desc.w[7] = sec;
                }
            }
        }

        desc.w[0] = rdes0; /* OWN cleared -> hand descriptor to CPU */
        esp_emac_write_desc(s, desc_addr, &desc);
        s->dma_curr_rx_desc = next_addr;

        if (desc_err) {
            s->dma_status |= DMA_ST_RU;
            if (!dic) {
                s->dma_status |= DMA_ST_RI;
            }
            esp_emac_inc_missed(s);
            esp_emac_set_rx_state(s, DMA_RS_SUSPENDED);
            esp_emac_update_irq(s);
            return;
        }

        if (last) {
            break;
        }

        desc_addr = next_addr;
        desc = next_desc;
    }

    if (!dic) {
        s->dma_status |= DMA_ST_RI;
    }
    esp_emac_set_rx_state(s, DMA_RS_WAITING);
    esp_emac_update_irq(s);
}

static bool esp_emac_can_receive(NetClientState *nc)
{
    ESPEmacState *s = ESP_EMAC(qemu_get_nic_opaque(nc));

    if (!(s->mac_config & MAC_CFG_RE)) {
        return false;
    }
    if (s->mac_pmt_csr & MAC_PMT_PWRDWN) {
        return (s->mac_pmt_csr & MAC_PMT_MGKPKTEN) != 0;
    }
    if (!(s->dma_op_mode & DMA_OMR_SR)) {
        return false;
    }
    return true;
}

static ssize_t esp_emac_receive(NetClientState *nc, const uint8_t *buf,
                                size_t len)
{
    ESPEmacState *s = ESP_EMAC(qemu_get_nic_opaque(nc));

    if (!esp_emac_can_receive(nc)) {
        return -1;
    }
    esp_emac_rx_frame(s, buf, len, false);
    return len;
}

static void esp_emac_link_status_changed(NetClientState *nc)
{
    ESPEmacState *s = ESP_EMAC(qemu_get_nic_opaque(nc));
    esp_emac_phy_refresh_caps(s);
    esp_emac_sync_rgmii_status(s, true);
}

/* ---- TX path ---- */

static void esp_emac_tx_checksum(uint8_t *frame, size_t len, uint32_t cic)
{
    if (cic == 0) {
        return;
    }
    int csum = CSUM_IP;
    if (cic >= 2) {
        csum |= CSUM_TCP | CSUM_UDP;
    }
    net_checksum_calculate(frame, len, csum);
}

static void esp_emac_tx_process(ESPEmacState *s)
{
    if (!(s->dma_op_mode & DMA_OMR_ST) || !(s->mac_config & MAC_CFG_TE)) {
        return;
    }
    if (s->dma_curr_tx_desc == 0) {
        s->dma_curr_tx_desc = s->dma_tx_base_addr & ~3U;
    }
    if (s->dma_curr_tx_desc == 0) {
        return;
    }

    bool enhanced = esp_emac_is_enhanced_desc(s);
    uint8_t tx_buf[ESP_EMAC_MAX_FRAME_LEN];
    size_t tx_len = 0;
    bool in_frame = false;
    bool dc = false;
    bool dp = false;
    bool ttse = false;
    uint32_t cic = 0;

    for (unsigned step = 0; step < ESP_EMAC_MAX_TX_DESCS_BATCH; step++) {
        uint32_t desc_addr = s->dma_curr_tx_desc;
        EmacDesc desc;

        if (esp_emac_read_desc(s, desc_addr, &desc) < 0) {
            s->dma_status |= DMA_ST_FBI;
            esp_emac_set_tx_state(s, DMA_TS_STOPPED);
            esp_emac_update_irq(s);
            return;
        }

        uint32_t tdes0 = desc.w[0];
        uint32_t tdes1 = desc.w[1];

        if (!(tdes0 & TDES0_OWN)) {
            s->dma_status |= DMA_ST_TU;
            esp_emac_set_tx_state(s, DMA_TS_SUSPENDED);
            esp_emac_update_irq(s);
            return;
        }

        bool fs, ls, ic, tch, ter;
        uint32_t tbs1, tbs2;
        if (enhanced) {
            fs = (tdes0 & TDES0_FS) != 0;
            ls = (tdes0 & TDES0_LS) != 0;
            ic = (tdes0 & TDES0_IC) != 0;
            tch = (tdes0 & TDES0_TCH) != 0;
            ter = (tdes0 & TDES0_TER) != 0;
            tbs1 = extract32(tdes1, 0, 13);
            tbs2 = extract32(tdes1, 16, 13);
        } else {
            fs = (tdes1 & N_TDES1_FS) != 0;
            ls = (tdes1 & N_TDES1_LS) != 0;
            ic = (tdes1 & N_TDES1_IC) != 0;
            tch = (tdes1 & N_TDES1_TCH) != 0;
            ter = (tdes1 & N_TDES1_TER) != 0;
            tbs1 = extract32(tdes1, 0, 11);
            tbs2 = extract32(tdes1, 11, 11);
        }

        if (fs) {
            tx_len = 0;
            in_frame = true;
            if (enhanced) {
                dc = (tdes0 & TDES0_DC) != 0;
                dp = (tdes0 & TDES0_DP) != 0;
                ttse = (tdes0 & TDES0_TTSE) != 0;
                cic = extract32(tdes0, TDES0_CIC_SHIFT, 2);
            } else {
                dc = (tdes1 & N_TDES1_DC) != 0;
                dp = (tdes1 & N_TDES1_DP) != 0;
                ttse = false;
                cic = extract32(tdes1, N_TDES1_CIC_SHIFT, 2);
            }
        }

        if (in_frame && tbs1 > 0) {
            size_t space = sizeof(tx_buf) - ESP_EMAC_FCS_LEN - tx_len;
            size_t copy = MIN((size_t)tbs1, space);
            s->dma_curr_tx_buf = desc.w[2];
            if (copy > 0 &&
                dma_memory_read(&address_space_memory, desc.w[2],
                                tx_buf + tx_len, copy,
                                MEMTXATTRS_UNSPECIFIED) != MEMTX_OK) {
                s->dma_status |= DMA_ST_FBI;
                esp_emac_set_tx_state(s, DMA_TS_STOPPED);
                esp_emac_update_irq(s);
                return;
            }
            tx_len += copy;
        }

        if (in_frame && !tch && tbs2 > 0) {
            size_t space = sizeof(tx_buf) - ESP_EMAC_FCS_LEN - tx_len;
            size_t copy = MIN((size_t)tbs2, space);
            s->dma_curr_tx_buf = desc.w[3];
            if (copy > 0 &&
                dma_memory_read(&address_space_memory, desc.w[3],
                                tx_buf + tx_len, copy,
                                MEMTXATTRS_UNSPECIFIED) != MEMTX_OK) {
                s->dma_status |= DMA_ST_FBI;
                esp_emac_set_tx_state(s, DMA_TS_STOPPED);
                esp_emac_update_irq(s);
                return;
            }
            tx_len += copy;
        }

        uint32_t next_addr = esp_emac_next_desc_addr(s, desc_addr,
                                                     s->dma_tx_base_addr & ~3U,
                                                     desc.w[3], tch, ter);

        /* Preserve control bits in enhanced TDES0, clear OWN and error bits */
        tdes0 &= ~(TDES0_OWN | TDES0_TTSS | TDES0_ES | TDES0_JT);

        bool do_send = false;
        size_t send_len = 0;
        bool send_has_fcs = false;

        if (in_frame && ls) {
            in_frame = false;

            /* Optional TX checksum offload */
            if (cic != 0 && tx_len >= 14) {
                esp_emac_tx_checksum(tx_buf, tx_len, cic);
            }

            /* Capture TX PTP timestamp on last segment if enabled */
            if (enhanced && ttse && s->support_ptp &&
                (s->ptp_tscr & PTP_TSCR_TSENA)) {
                uint64_t ts_ns = esp_emac_ptp_now_ns(s);
                desc.w[6] = esp_emac_ptp_ns_to_subsec(
                                s, (uint32_t)(ts_ns % 1000000000ULL));
                desc.w[7] = (uint32_t)(ts_ns / 1000000000ULL);
                tdes0 |= TDES0_TTSS;
            }

            /* Pad short frames when DP=0 and CRC append is enabled */
            if (!dp && !dc && tx_len < ESP_EMAC_MIN_FRAME_NO_FCS) {
                memset(tx_buf + tx_len, 0, ESP_EMAC_MIN_FRAME_NO_FCS - tx_len);
                tx_len = ESP_EMAC_MIN_FRAME_NO_FCS;
            }

            if (esp_emac_is_loopback(s)) {
                if (!dc) {
                    uint32_t fcs = crc32(0, tx_buf, tx_len);
                    stl_le_p(tx_buf + tx_len, fcs);
                    send_len = tx_len + ESP_EMAC_FCS_LEN;
                } else {
                    send_len = tx_len;
                }
                send_has_fcs = true;
                do_send = true;
            } else if (s->nic && !qemu_get_queue(s->nic)->link_down) {
                /*
                 * QEMU net layer expects Ethernet frames without FCS.
                 * If DC=1, guest supplied its own 4-byte FCS at the end.
                 */
                send_len = (dc && tx_len >= ESP_EMAC_FCS_LEN)
                               ? (tx_len - ESP_EMAC_FCS_LEN)
                               : tx_len;
                send_has_fcs = false;
                do_send = (send_len > 0);
            }

            if (ic) {
                s->dma_status |= DMA_ST_TI;
            }
        }

        desc.w[0] = tdes0;
        esp_emac_write_desc(s, desc_addr, &desc);
        s->dma_curr_tx_desc = next_addr;

        if (do_send) {
            if (send_has_fcs) {
                esp_emac_rx_frame(s, tx_buf, send_len, true);
            } else {
                qemu_send_packet(qemu_get_queue(s->nic), tx_buf, send_len);
            }
        }
    }

    esp_emac_update_irq(s);
}

/* ---- Reset helpers ---- */

static void esp_emac_soft_reset(ESPEmacState *s)
{
    timer_del(&s->ptp_timer);

    s->mac_config = s->support_1000m ? 0 : MAC_CFG_PS;
    s->mac_frame_filter = 0;
    s->mac_hash_high = 0;
    s->mac_hash_low = 0;
    s->mac_gmii_addr = 0;
    s->mac_gmii_data = 0;
    s->mac_flow_ctrl = 0;
    s->mac_vlan_tag = 0;
    memset(s->mac_pmt_rwuffr, 0, sizeof(s->mac_pmt_rwuffr));
    s->mac_pmt_csr = 0;
    s->mac_lpi_csr = 0;
    s->mac_lpi_timers = 0x03E80000U;
    s->mac_int_status = 0;
    s->mac_int_mask = 0;

    s->mac_addr0_hi = MAC_ADDR_HI_AE | 0xFFFFU;
    s->mac_addr0_lo = 0xFFFFFFFFU;
    for (unsigned i = 0; i < ESP_EMAC_MAX_ADDR_SLOTS; i++) {
        if (i < s->max_mac_addrs) {
            s->mac_addr_hi[i] = 0x0000FFFFU;
            s->mac_addr_lo[i] = 0xFFFFFFFFU;
        } else {
            s->mac_addr_hi[i] = 0;
            s->mac_addr_lo[i] = 0;
        }
    }
    s->mac_wdog_to = 0;

    s->ptp_tscr = s->support_ptp ? PTP_TSCR_TSIPV4ENA : 0;
    s->ptp_ssir = 0;
    s->ptp_stsur = 0;
    s->ptp_stnsur = 0;
    s->ptp_tsar = 0;
    s->ptp_ttsr = 0;
    s->ptp_ttnsr = 0;
    s->ptp_sthwsr = 0;
    s->ptp_tssr = 0;
    s->ptp_ppscr = 0;
    s->ptp_aux_ns = 0;
    s->ptp_aux_s = 0;
    s->ptp_av_ctrl = 0;
    memset(s->ptp_pps_regs, 0, sizeof(s->ptp_pps_regs));
    s->ptp_base_vns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->ptp_base_ns = 0;

    s->dma_bus_mode = 0x00020100U; /* SWR cleared, PBL=1, RPBL=1 */
    s->dma_rx_base_addr = 0;
    s->dma_tx_base_addr = 0;
    s->dma_status = 0;
    s->dma_op_mode = 0;
    s->dma_intr_en = 0;
    s->dma_missed_frame = 0;
    s->dma_rx_intr_wdt = 0;
    s->dma_axi_bus_mode = 0;
    s->dma_curr_tx_desc = 0;
    s->dma_curr_rx_desc = 0;
    s->dma_curr_tx_buf = 0;
    s->dma_curr_rx_buf = 0;

    esp_emac_sync_rgmii_status(s, false);
    esp_emac_update_irq(s);
}

/* ---- MAC + PTP MMIO handlers (Region 0) ---- */

static uint32_t esp_emac_mac_read32(ESPEmacState *s, hwaddr addr,
                                    bool side_effects)
{
    uint32_t val = 0;

    if (addr >= MAC_ADDR1_HI_OFF && addr <= MAC_ADDR15_LO_OFF) {
        unsigned slot = (addr - MAC_ADDR1_HI_OFF) / 8;
        if (slot < s->max_mac_addrs) {
            return ((addr & 4) == 0) ? s->mac_addr_hi[slot]
                                     : s->mac_addr_lo[slot];
        }
        return 0;
    }

    if (addr >= PTP_PPS_REGS_START_OFF && addr < PTP_PPS_REGS_END_OFF) {
        if (!s->support_ptp) {
            return 0;
        }
        return s->ptp_pps_regs[(addr - PTP_PPS_REGS_START_OFF) / 4];
    }

    switch (addr) {
    case MAC_CONFIG_OFF:
        val = s->mac_config;
        break;
    case MAC_FRAME_FILTER_OFF:
        val = s->mac_frame_filter;
        break;
    case MAC_HASH_HIGH_OFF:
        val = s->mac_hash_high;
        break;
    case MAC_HASH_LOW_OFF:
        val = s->mac_hash_low;
        break;
    case MAC_GMII_ADDR_OFF:
        val = s->mac_gmii_addr & ~MAC_GMII_GB;
        break;
    case MAC_GMII_DATA_OFF:
        val = s->mac_gmii_data & 0xFFFFU;
        break;
    case MAC_FLOW_CTRL_OFF:
        val = s->mac_flow_ctrl;
        break;
    case MAC_VLAN_TAG_OFF:
        val = s->mac_vlan_tag;
        break;
    case MAC_VERSION_OFF:
        val = ESP_EMAC_VERSION;
        break;
    case MAC_DEBUG_OFF:
        val = 0; /* TX/RX engines complete synchronously and are idle */
        break;
    case MAC_PMT_RWUFFR_OFF: {
        uint32_t ptr = extract32(s->mac_pmt_csr, MAC_PMT_RWKPTR_SHIFT, 3);
        val = s->mac_pmt_rwuffr[ptr];
        if (side_effects) {
            s->mac_pmt_csr = deposit32(s->mac_pmt_csr, MAC_PMT_RWKPTR_SHIFT, 3,
                                       (ptr + 1) & 7U);
        }
        break;
    }
    case MAC_PMT_CSR_OFF:
        val = s->mac_pmt_csr;
        /* Reading PMT_CSR clears MGKPRCVD and RWKPRCVD and drops PMT IRQ */
        if (side_effects &&
            (s->mac_pmt_csr & (MAC_PMT_MGKPRCVD | MAC_PMT_RWKPRCVD))) {
            s->mac_pmt_csr &= ~(MAC_PMT_MGKPRCVD | MAC_PMT_RWKPRCVD);
            s->mac_int_status &= ~MAC_INT_PMT;
            esp_emac_update_irq(s);
        }
        break;
    case MAC_LPI_CSR_OFF:
        val = s->mac_lpi_csr;
        if (side_effects && (s->mac_int_status & MAC_INT_LPI)) {
            s->mac_int_status &= ~MAC_INT_LPI;
            esp_emac_update_irq(s);
        }
        break;
    case MAC_LPI_TIMERS_OFF:
        val = s->mac_lpi_timers;
        break;
    case MAC_INT_STATUS_OFF:
        val = s->mac_int_status;
        break;
    case MAC_INT_MASK_OFF:
        val = s->mac_int_mask;
        break;
    case MAC_ADDR0_HI_OFF:
        val = s->mac_addr0_hi | MAC_ADDR_HI_AE;
        break;
    case MAC_ADDR0_LO_OFF:
        val = s->mac_addr0_lo;
        break;
    case MAC_RGMII_STATUS_OFF:
        esp_emac_sync_rgmii_status(s, false);
        val = s->mac_rgmii_status;
        if (side_effects && (s->mac_int_status & MAC_INT_RGSMII)) {
            s->mac_int_status &= ~MAC_INT_RGSMII;
            esp_emac_update_irq(s);
        }
        break;
    case MAC_WDOG_TO_OFF:
        val = s->mac_wdog_to;
        break;

    /* IEEE 1588v2 PTP registers */
    case PTP_TSCR_OFF:
        val = s->support_ptp ? s->ptp_tscr : 0;
        break;
    case PTP_SSIR_OFF:
        val = s->support_ptp ? s->ptp_ssir : 0;
        break;
    case PTP_STSR_OFF:
        if (s->support_ptp) {
            uint64_t now_ns = esp_emac_ptp_now_ns(s);
            val = (uint32_t)(now_ns / 1000000000ULL);
        }
        break;
    case PTP_STNSR_OFF:
        if (s->support_ptp) {
            uint64_t now_ns = esp_emac_ptp_now_ns(s);
            val = esp_emac_ptp_ns_to_subsec(s,
                                            (uint32_t)(now_ns % 1000000000ULL));
        }
        break;
    case PTP_STSUR_OFF:
        val = s->support_ptp ? s->ptp_stsur : 0;
        break;
    case PTP_STNSUR_OFF:
        val = s->support_ptp ? s->ptp_stnsur : 0;
        break;
    case PTP_TSAR_OFF:
        val = s->support_ptp ? s->ptp_tsar : 0;
        break;
    case PTP_TTSR_OFF:
        val = s->support_ptp ? s->ptp_ttsr : 0;
        break;
    case PTP_TTNSR_OFF:
        val = s->support_ptp ? (s->ptp_ttnsr & 0x7FFFFFFFU) : 0;
        break;
    case PTP_STHWSR_OFF:
        val = s->support_ptp ? (s->ptp_sthwsr & 0xFFFFU) : 0;
        break;
    case PTP_TSSR_OFF:
        if (s->support_ptp) {
            val = s->ptp_tssr;
            if (side_effects) {
                s->ptp_tssr = 0;
                if (s->mac_int_status & MAC_INT_TS) {
                    s->mac_int_status &= ~MAC_INT_TS;
                    esp_emac_update_irq(s);
                }
            }
        }
        break;
    case PTP_PPSCR_OFF:
        val = s->support_ptp ? s->ptp_ppscr : 0;
        break;
    case PTP_AUX_NS_OFF:
        val = s->support_ptp ? s->ptp_aux_ns : 0;
        break;
    case PTP_AUX_S_OFF:
        val = s->support_ptp ? s->ptp_aux_s : 0;
        break;
    case PTP_AV_CTRL_OFF:
        val = s->support_ptp ? s->ptp_av_ctrl : 0;
        break;
    default:
        break;
    }

    return val;
}

static uint64_t esp_emac_mac_read(void *opaque, hwaddr addr, unsigned size)
{
    ESPEmacState *s = ESP_EMAC(opaque);
    uint32_t word = esp_emac_mac_read32(s, addr & ~3ULL, true);
    unsigned shift = (addr & 3U) * 8U;
    uint32_t mask = (size >= 4) ? 0xFFFFFFFFU : ((1U << (size * 8U)) - 1U);
    return (word >> shift) & mask;
}

static void esp_emac_mac_write32(ESPEmacState *s, hwaddr addr, uint32_t v)
{
    if (addr >= MAC_ADDR1_HI_OFF && addr <= MAC_ADDR15_LO_OFF) {
        unsigned slot = (addr - MAC_ADDR1_HI_OFF) / 8;
        if (slot < s->max_mac_addrs) {
            if ((addr & 4) == 0) {
                s->mac_addr_hi[slot] = v & 0xFF00FFFFU;
            } else {
                s->mac_addr_lo[slot] = v;
            }
        }
        return;
    }

    if (addr >= PTP_PPS_REGS_START_OFF && addr < PTP_PPS_REGS_END_OFF) {
        if (s->support_ptp) {
            s->ptp_pps_regs[(addr - PTP_PPS_REGS_START_OFF) / 4] = v;
        }
        return;
    }

    switch (addr) {
    case MAC_CONFIG_OFF: {
        uint32_t old = s->mac_config;
        s->mac_config = v;
        if (!s->support_1000m) {
            s->mac_config |= MAC_CFG_PS;
        }
        if ((s->mac_config & MAC_CFG_RE) && !(old & MAC_CFG_RE) &&
            (s->dma_op_mode & DMA_OMR_SR) && s->nic) {
            qemu_flush_queued_packets(qemu_get_queue(s->nic));
        }
        if ((s->mac_config & MAC_CFG_TE) && !(old & MAC_CFG_TE) &&
            (s->dma_op_mode & DMA_OMR_ST)) {
            esp_emac_tx_process(s);
        }
        break;
    }
    case MAC_FRAME_FILTER_OFF:
        s->mac_frame_filter = v;
        break;
    case MAC_HASH_HIGH_OFF:
        s->mac_hash_high = v;
        break;
    case MAC_HASH_LOW_OFF:
        s->mac_hash_low = v;
        break;
    case MAC_GMII_ADDR_OFF:
        s->mac_gmii_addr = v & ~MAC_GMII_GB;
        if (v & MAC_GMII_GB) {
            uint8_t phy_addr = extract32(v, 11, 5);
            uint8_t phy_reg = extract32(v, 6, 5);
            if (v & MAC_GMII_GW) {
                esp_emac_phy_write(s, phy_addr, phy_reg,
                                   s->mac_gmii_data & 0xFFFFU);
            } else {
                s->mac_gmii_data = esp_emac_phy_read(s, phy_addr, phy_reg);
            }
        }
        break;
    case MAC_GMII_DATA_OFF:
        s->mac_gmii_data = v & 0xFFFFU;
        break;
    case MAC_FLOW_CTRL_OFF:
        s->mac_flow_ctrl = v & ~MAC_FC_FCB;
        break;
    case MAC_VLAN_TAG_OFF:
        s->mac_vlan_tag = v;
        break;
    case MAC_PMT_RWUFFR_OFF: {
        uint32_t ptr = extract32(s->mac_pmt_csr, MAC_PMT_RWKPTR_SHIFT, 3);
        s->mac_pmt_rwuffr[ptr] = v;
        s->mac_pmt_csr = deposit32(s->mac_pmt_csr, MAC_PMT_RWKPTR_SHIFT, 3,
                                   (ptr + 1) & 7U);
        break;
    }
    case MAC_PMT_CSR_OFF: {
        uint32_t ro_bits = s->mac_pmt_csr & (MAC_PMT_MGKPRCVD |
                                             MAC_PMT_RWKPRCVD |
                                             MAC_PMT_RWKPTR_MASK);
        uint32_t rw_mask = MAC_PMT_PWRDWN | MAC_PMT_MGKPKTEN |
                           MAC_PMT_RWKPKTEN | MAC_PMT_GLBLUCAST;
        s->mac_pmt_csr = ro_bits | (v & rw_mask);
        if (v & MAC_PMT_RWKFILTRST) {
            s->mac_pmt_csr &= ~MAC_PMT_RWKPTR_MASK;
        }
        break;
    }
    case MAC_LPI_CSR_OFF:
        s->mac_lpi_csr = (s->mac_lpi_csr & 0x0000FFFFU) | (v & 0xFFFF0000U);
        break;
    case MAC_LPI_TIMERS_OFF:
        s->mac_lpi_timers = v & 0x03FFFFFFU;
        break;
    case MAC_INT_MASK_OFF:
        s->mac_int_mask = v;
        esp_emac_update_irq(s);
        break;
    case MAC_ADDR0_HI_OFF:
        s->mac_addr0_hi = (v & 0x0000FFFFU) | MAC_ADDR_HI_AE;
        break;
    case MAC_ADDR0_LO_OFF:
        s->mac_addr0_lo = v;
        break;
    case MAC_WDOG_TO_OFF:
        s->mac_wdog_to = v & 0x00013FFFU;
        break;

    /* IEEE 1588v2 PTP registers */
    case PTP_TSCR_OFF:
        if (!s->support_ptp) {
            break;
        }
        esp_emac_ptp_sync(s);
        s->ptp_tscr = v & ~(PTP_TSCR_TSINIT | PTP_TSCR_TSUPDT |
                            PTP_TSCR_TSADDREG);
        if (v & PTP_TSCR_TSINIT) {
            uint32_t sub_ns = esp_emac_ptp_subsec_to_ns(
                                  s, s->ptp_stnsur & 0x7FFFFFFFU);
            s->ptp_base_ns = (uint64_t)s->ptp_stsur * 1000000000ULL + sub_ns;
            s->ptp_base_vns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        }
        if (v & PTP_TSCR_TSUPDT) {
            uint32_t sub_ns = esp_emac_ptp_subsec_to_ns(
                                  s, s->ptp_stnsur & 0x7FFFFFFFU);
            uint64_t off_ns = (uint64_t)s->ptp_stsur * 1000000000ULL + sub_ns;
            if (s->ptp_stnsur & BIT(31)) {
                s->ptp_base_ns = (s->ptp_base_ns > off_ns)
                                     ? (s->ptp_base_ns - off_ns)
                                     : 0;
            } else {
                s->ptp_base_ns += off_ns;
            }
            s->ptp_base_vns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        }
        esp_emac_ptp_rearm_timer(s);
        break;
    case PTP_SSIR_OFF:
        if (s->support_ptp) {
            esp_emac_ptp_sync(s);
            s->ptp_ssir = v & 0xFFU;
            esp_emac_ptp_rearm_timer(s);
        }
        break;
    case PTP_STSUR_OFF:
        if (s->support_ptp) {
            s->ptp_stsur = v;
        }
        break;
    case PTP_STNSUR_OFF:
        if (s->support_ptp) {
            s->ptp_stnsur = v;
        }
        break;
    case PTP_TSAR_OFF:
        if (s->support_ptp) {
            esp_emac_ptp_sync(s);
            s->ptp_tsar = v;
            esp_emac_ptp_rearm_timer(s);
        }
        break;
    case PTP_TTSR_OFF:
        if (s->support_ptp) {
            s->ptp_ttsr = v;
            esp_emac_ptp_rearm_timer(s);
        }
        break;
    case PTP_TTNSR_OFF:
        if (s->support_ptp) {
            s->ptp_ttnsr = v & 0x7FFFFFFFU;
            esp_emac_ptp_rearm_timer(s);
        }
        break;
    case PTP_STHWSR_OFF:
        if (s->support_ptp) {
            s->ptp_sthwsr = v & 0xFFFFU;
        }
        break;
    case PTP_PPSCR_OFF:
        if (s->support_ptp) {
            s->ptp_ppscr = v;
        }
        break;
    case PTP_AV_CTRL_OFF:
        if (s->support_ptp) {
            s->ptp_av_ctrl = v;
        }
        break;
    default:
        break;
    }
}

static void esp_emac_mac_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned size)
{
    ESPEmacState *s = ESP_EMAC(opaque);
    hwaddr aligned = addr & ~3ULL;
    uint32_t v = (uint32_t)value;

    if (size < 4 || (addr & 3U)) {
        unsigned shift = (addr & 3U) * 8U;
        uint32_t mask = ((1U << (size * 8U)) - 1U) << shift;
        uint32_t cur = esp_emac_mac_read32(s, aligned, false);
        v = (cur & ~mask) | ((v << shift) & mask);
    }
    esp_emac_mac_write32(s, aligned, v);
}

/* ---- DMA MMIO handlers (Region 1) ---- */

static uint32_t esp_emac_hw_feature(const ESPEmacState *s)
{
    uint32_t feat = HWF_MIISEL | HWF_HDSEL | HWF_HASHSEL | HWF_SMASEL |
                    HWF_RWKSEL | HWF_MGKSEL | HWF_EEESEL | HWF_TXCOESEL |
                    HWF_RXTYP2COE | HWF_ENHDESSEL | HWF_SAVLANINS;

    if (s->support_1000m) {
        feat |= HWF_GMIISEL;
    }
    if (s->max_mac_addrs > 0) {
        feat |= HWF_ADDMACADRSEL;
    }
    if (s->support_ptp) {
        feat |= HWF_TSVER2SEL | HWF_INTTSEN | HWF_FLEXIPPSEN;
    }
    feat |= ((uint32_t)(s->phy_intf_sel & 0x7U)) << HWF_ACTPHYIF_SHIFT;
    return feat;
}

static uint32_t esp_emac_dma_read32(ESPEmacState *s, hwaddr addr,
                                    bool side_effects)
{
    uint32_t val = 0;

    switch (addr) {
    case DMA_BUS_MODE_OFF:
        val = s->dma_bus_mode;
        break;
    case DMA_RX_BASE_ADDR_OFF:
        val = s->dma_rx_base_addr;
        break;
    case DMA_TX_BASE_ADDR_OFF:
        val = s->dma_tx_base_addr;
        break;
    case DMA_STATUS_OFF:
        val = s->dma_status;
        break;
    case DMA_OP_MODE_OFF:
        val = s->dma_op_mode;
        break;
    case DMA_INTR_EN_OFF:
        val = s->dma_intr_en;
        break;
    case DMA_MISSED_FRAME_OFF:
        val = s->dma_missed_frame;
        if (side_effects) {
            s->dma_missed_frame = 0;
        }
        break;
    case DMA_RX_INTR_WDT_OFF:
        val = s->dma_rx_intr_wdt;
        break;
    case DMA_AXI_BUS_MODE_OFF:
        val = s->dma_axi_bus_mode;
        break;
    case DMA_AHB_AXI_STATUS_OFF:
        val = 0;
        break;
    case DMA_CURR_TX_DESC_OFF:
        val = s->dma_curr_tx_desc;
        break;
    case DMA_CURR_RX_DESC_OFF:
        val = s->dma_curr_rx_desc;
        break;
    case DMA_CURR_TX_BUF_OFF:
        val = s->dma_curr_tx_buf;
        break;
    case DMA_CURR_RX_BUF_OFF:
        val = s->dma_curr_rx_buf;
        break;
    case DMA_HW_FEATURE_OFF:
        val = esp_emac_hw_feature(s);
        break;
    default:
        break;
    }

    return val;
}

static uint64_t esp_emac_dma_read(void *opaque, hwaddr addr, unsigned size)
{
    ESPEmacState *s = ESP_EMAC(opaque);
    uint32_t word = esp_emac_dma_read32(s, addr & ~3ULL, true);
    unsigned shift = (addr & 3U) * 8U;
    uint32_t mask = (size >= 4) ? 0xFFFFFFFFU : ((1U << (size * 8U)) - 1U);
    return (word >> shift) & mask;
}

static void esp_emac_dma_write32(ESPEmacState *s, hwaddr addr, uint32_t v)
{
    switch (addr) {
    case DMA_BUS_MODE_OFF:
        if (v & DMA_BMR_SWR) {
            esp_emac_soft_reset(s);
            break;
        }
        s->dma_bus_mode = v & ~DMA_BMR_SWR;
        break;
    case DMA_TX_POLL_DEMAND_OFF:
        esp_emac_tx_process(s);
        break;
    case DMA_RX_POLL_DEMAND_OFF:
        if (s->dma_op_mode & DMA_OMR_SR) {
            esp_emac_set_rx_state(s, DMA_RS_WAITING);
            if (s->nic) {
                qemu_flush_queued_packets(qemu_get_queue(s->nic));
            }
        }
        break;
    case DMA_RX_BASE_ADDR_OFF:
        s->dma_rx_base_addr = v & ~3U;
        if (!(s->dma_op_mode & DMA_OMR_SR)) {
            s->dma_curr_rx_desc = s->dma_rx_base_addr;
        }
        break;
    case DMA_TX_BASE_ADDR_OFF:
        s->dma_tx_base_addr = v & ~3U;
        if (!(s->dma_op_mode & DMA_OMR_ST)) {
            s->dma_curr_tx_desc = s->dma_tx_base_addr;
        }
        break;
    case DMA_STATUS_OFF:
        s->dma_status &= ~(v & DMA_ST_W1C_MASK);
        esp_emac_update_irq(s);
        break;
    case DMA_OP_MODE_OFF: {
        uint32_t old = s->dma_op_mode;
        s->dma_op_mode = v & ~DMA_OMR_FTF;

        if ((v & DMA_OMR_SR) && !(old & DMA_OMR_SR)) {
            s->dma_curr_rx_desc = s->dma_rx_base_addr & ~3U;
            esp_emac_set_rx_state(s, DMA_RS_WAITING);
            if ((s->mac_config & MAC_CFG_RE) && s->nic) {
                qemu_flush_queued_packets(qemu_get_queue(s->nic));
            }
        } else if (!(v & DMA_OMR_SR) && (old & DMA_OMR_SR)) {
            esp_emac_set_rx_state(s, DMA_RS_STOPPED);
            s->dma_status |= DMA_ST_RPS;
        }

        if ((v & DMA_OMR_ST) && !(old & DMA_OMR_ST)) {
            s->dma_curr_tx_desc = s->dma_tx_base_addr & ~3U;
            esp_emac_set_tx_state(s, DMA_TS_SUSPENDED);
            esp_emac_tx_process(s);
        } else if (!(v & DMA_OMR_ST) && (old & DMA_OMR_ST)) {
            esp_emac_set_tx_state(s, DMA_TS_STOPPED);
            s->dma_status |= DMA_ST_TPS;
        }

        esp_emac_update_irq(s);
        break;
    }
    case DMA_INTR_EN_OFF:
        s->dma_intr_en = v & DMA_ST_W1C_MASK;
        esp_emac_update_irq(s);
        break;
    case DMA_RX_INTR_WDT_OFF:
        s->dma_rx_intr_wdt = v & 0xFFU;
        break;
    case DMA_AXI_BUS_MODE_OFF:
        s->dma_axi_bus_mode = v;
        break;
    default:
        break;
    }
}

static void esp_emac_dma_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned size)
{
    ESPEmacState *s = ESP_EMAC(opaque);
    hwaddr aligned = addr & ~3ULL;
    uint32_t v = (uint32_t)value;

    if (size < 4 || (addr & 3U)) {
        unsigned shift = (addr & 3U) * 8U;
        uint32_t mask = ((1U << (size * 8U)) - 1U) << shift;
        uint32_t cur = esp_emac_dma_read32(s, aligned, false);
        v = (cur & ~mask) | ((v << shift) & mask);
    }
    esp_emac_dma_write32(s, aligned, v);
}

/* ---- External SoC glue hooks ---- */

void esp_emac_set_phy_intf(ESPEmacState *s, uint8_t phy_intf_sel)
{
    bool was_gbe = esp_emac_phy_is_gbe(s);
    s->phy_intf_sel = phy_intf_sel & 0x7U;
    bool is_gbe = esp_emac_phy_is_gbe(s);

    if (is_gbe != was_gbe) {
        if (is_gbe) {
            s->phy_regs[MII_CTRL1000] = MII_CTRL1000_FULL | MII_CTRL1000_HALF;
            s->phy_regs[MII_BMCR] = (s->phy_regs[MII_BMCR] & ~MII_BMCR_SPEED100)
                                    | MII_BMCR_SPEED1000;
        } else {
            s->phy_regs[MII_CTRL1000] = 0;
            s->phy_regs[MII_BMCR] =
                (s->phy_regs[MII_BMCR] & ~MII_BMCR_SPEED1000) |
                MII_BMCR_SPEED100;
        }
    }
    esp_emac_phy_refresh_caps(s);
}

void esp_emac_set_ptp_clk_hz(ESPEmacState *s, uint32_t clk_hz)
{
    esp_emac_ptp_sync(s);
    s->ptp_clk_hz = clk_hz;
    esp_emac_ptp_rearm_timer(s);
}

static void esp_emac_reset_gpio(void *opaque, int n, int level)
{
    ESPEmacState *s = ESP_EMAC(opaque);
    if (level) {
        esp_emac_soft_reset(s);
    }
}

/* ---- QOM / SysBus boilerplate ---- */

static const MemoryRegionOps esp_emac_mac_ops = {
    .read = esp_emac_mac_read,
    .write = esp_emac_mac_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .valid.unaligned = true,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
    .impl.unaligned = true,
};

static const MemoryRegionOps esp_emac_dma_ops = {
    .read = esp_emac_dma_read,
    .write = esp_emac_dma_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .valid.unaligned = true,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
    .impl.unaligned = true,
};

static NetClientInfo esp_emac_net_info = {
    .type = NET_CLIENT_DRIVER_NIC,
    .size = sizeof(NICState),
    .can_receive = esp_emac_can_receive,
    .receive = esp_emac_receive,
    .link_status_changed = esp_emac_link_status_changed,
};

static void esp_emac_reset_hold(Object *obj, ResetType type)
{
    ESPEmacState *s = ESP_EMAC(obj);
    esp_emac_phy_reset(s);
    esp_emac_soft_reset(s);
}

static void esp_emac_realize(DeviceState *dev, Error **errp)
{
    ESPEmacState *s = ESP_EMAC(dev);

    if (s->max_mac_addrs > ESP_EMAC_MAX_ADDR_SLOTS) {
        s->max_mac_addrs = ESP_EMAC_MAX_ADDR_SLOTS;
    }

    s->phy_intf_sel = s->support_1000m ? ESP_EMAC_PHY_INTF_RGMII
                                       : ESP_EMAC_PHY_INTF_RMII;

    timer_init_ns(&s->ptp_timer, QEMU_CLOCK_VIRTUAL,
                  esp_emac_ptp_timer_cb, s);

    qemu_macaddr_default_if_unset(&s->conf.macaddr);
    s->nic = qemu_new_nic(&esp_emac_net_info, &s->conf,
                          object_get_typename(OBJECT(dev)), dev->id,
                          &dev->mem_reentrancy_guard, s);
    qemu_format_nic_info_str(qemu_get_queue(s->nic), s->conf.macaddr.a);

    esp_emac_phy_reset(s);
    esp_emac_soft_reset(s);
}

static void esp_emac_init(Object *obj)
{
    ESPEmacState *s = ESP_EMAC(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    memory_region_init_io(&s->mac_iomem, obj, &esp_emac_mac_ops, s,
                          TYPE_ESP_EMAC ".mac", ESP_EMAC_MAC_IO_SIZE);
    memory_region_init_io(&s->dma_iomem, obj, &esp_emac_dma_ops, s,
                          TYPE_ESP_EMAC ".dma", ESP_EMAC_DMA_IO_SIZE);

    sysbus_init_mmio(sbd, &s->mac_iomem);
    sysbus_init_mmio(sbd, &s->dma_iomem);
    sysbus_init_irq(sbd, &s->irq);

    qdev_init_gpio_in_named(DEVICE(s), esp_emac_reset_gpio,
                            ESP_EMAC_RESET_GPIO, 1);
}

static Property esp_emac_props[] = {
    DEFINE_NIC_PROPERTIES(ESPEmacState, conf),
    DEFINE_PROP_UINT8("phy-addr", ESPEmacState, phy_addr, 0),
    DEFINE_PROP_UINT16("phy-id1", ESPEmacState, phy_id1, RTL8211E_PHYID1),
    DEFINE_PROP_UINT16("phy-id2", ESPEmacState, phy_id2, RTL8211E_PHYID2),
    DEFINE_PROP_UINT8("max-mac-addrs", ESPEmacState, max_mac_addrs, 8),
    DEFINE_PROP_BOOL("support-1000m", ESPEmacState, support_1000m, true),
    DEFINE_PROP_BOOL("support-ptp", ESPEmacState, support_ptp, true),
    DEFINE_PROP_UINT32("ptp-clk-hz", ESPEmacState, ptp_clk_hz, 40000000),
    DEFINE_PROP_END_OF_LIST(),
};

static void esp_emac_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    dc->realize = esp_emac_realize;
    dc->desc = "Espressif Synopsys DesignWare Ethernet MAC";
    rc->phases.hold = esp_emac_reset_hold;
    device_class_set_props(dc, esp_emac_props);
    set_bit(DEVICE_CATEGORY_NETWORK, dc->categories);
}

static const TypeInfo esp_emac_info = {
    .name = TYPE_ESP_EMAC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(ESPEmacState),
    .instance_init = esp_emac_init,
    .class_init = esp_emac_class_init,
};

static void esp_emac_register_types(void)
{
    type_register_static(&esp_emac_info);
}

type_init(esp_emac_register_types)

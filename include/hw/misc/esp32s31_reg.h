/*
 * ESP32-S31 register base addresses and SoC definitions
 *
 * Standalone header — do not include other SOC reg headers.
 * Bases from IDF: components/soc/esp32s31/register/soc/reg_base.h
 * Interrupt sources from: components/soc/esp32s31/include/soc/interrupts.h
 *
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#pragma once

/* ---- CPU subsystem / CLIC ---- */
#define DR_REG_CLIC_BASE                        0x10800000
#define DR_REG_CLIC_CTRL_BASE                   0x10801000
#define DR_REG_CLIC_CORE1_BASE                  0x10810000
#define DR_REG_SCLIC_BASE                       0x10A00000
#define DR_REG_SCLIC_CORE1_BASE                 0x10A10000

/* ---- HP peripheral window (0x20100000..0x20700000) ---- */
#define DR_REG_MODEM_LPCON_BASE                 0x2010F000
#define DR_REG_I2C_ANA_MST_BASE                 0x2010F800

#define DR_REG_SDMMC_BASE                       0x20342000
#define DR_REG_AHB_DMA_BASE                     0x20343000
#define DR_REG_AXI_DMA_BASE                     0x20348000
#define DR_REG_GMAC_BASE                        0x20350000
#define DR_REG_EMAC_BASE                        DR_REG_GMAC_BASE
#define DR_REG_EMAC_DMA_BASE                    0x20351000
#define DR_REG_CNNT_SYS_BASE                    0x20359000

#define DR_REG_UART0_BASE                       0x2038A000
#define DR_REG_UART1_BASE                       0x2038B000
#define DR_REG_UART2_BASE                       0x2038C000
#define DR_REG_UART3_BASE                       0x2038D000
#define DR_REG_GPSPI2_BASE                      0x2038F000
#define DR_REG_GPSPI3_BASE                      0x20390000
#define DR_REG_SPI2_BASE                        DR_REG_GPSPI2_BASE
#define DR_REG_SPI3_BASE                        DR_REG_GPSPI3_BASE
#define DR_REG_USB_SERIAL_JTAG_BASE             0x20391000
#define DR_REG_SYSTIMER_BASE                    0x20399000

#define DR_REG_FLASH_SPI0_BASE                  0x20500000
#define DR_REG_FLASH_SPI1_BASE                  0x20501000
#define DR_REG_SPI1_BASE                        DR_REG_FLASH_SPI1_BASE
#define DR_REG_PSRAM_MSPI0_BASE                 0x20502000
#define DR_REG_PSRAM_MSPI1_BASE                 0x20503000

#define DR_REG_AES_BASE                         0x20508000
#define DR_REG_SHA_BASE                         0x20509000
#define DR_REG_RSA_BASE                         0x2050A000
#define DR_REG_ECC_MULT_BASE                    0x2050B000
#define DR_REG_ECDSA_BASE                       0x2050E000

#define DR_REG_TIMERGROUP0_BASE                 0x20580000
#define DR_REG_TIMERGROUP1_BASE                 0x20581000
#define DR_REG_IO_MUX_BASE                      0x20582000
#define DR_REG_GPIO_BASE                        0x20583000
#define DR_REG_INTERRUPT_CORE0_BASE             0x20585000
#define DR_REG_INTERRUPT_CORE1_BASE             0x20585800
#define DR_REG_HP_SYS_BASE                      0x20586000
#define DR_REG_HP_SYS_CLKRST_BASE               0x20587000
#define DR_REG_CNNT_PAD_CTRL_BASE               0x20588000
#define DR_REG_HP_ALIVE_SYS_BASE                0x20589000

/* ---- LP AON / LP peri (0x20700000..0x20820000) ---- */
#define DR_REG_LP_SYS_BASE                      0x20700000
#define DR_REG_LP_AONCLKRST_BASE                0x20701000
#define DR_REG_PMU_BASE                         0x20704000
#define DR_REG_LP_PERICLKRST_BASE               0x20710000
#define DR_REG_EFUSE_BASE                       0x20715000
#define DR_REG_LP_I2C_ANA_MST_BASE              0x20813000
#define DR_REG_TRNG_BASE                        0x20814000

/* ---- Cache / CPU peripherals ---- */
#define DR_REG_CACHE_BASE                       0x2C000000

/* ---- SoC constants ---- */
#define ESP32S31_PERIPH_START_ADDR              0x20100000
#define ESP32S31_PERIPH_SIZE                    0x00600000
#define ESP32S31_CPU_COUNT                      2
#define ESP32S31_HP_UART_COUNT                  4
#define ESP32S31_UART_COUNT                     ESP32S31_HP_UART_COUNT
#define ESP32S31_INT_MATRIX_INPUTS              169
/*
 * CLIC reserves lines 0..15 for core-local interrupts and maps the interrupt
 * matrix outputs above them (16..47), for 48 total CLIC lines.
 */
#define ESP32S31_CPU_INT_COUNT                  47
#define ESP32S31_CLIC_NUM_INT                   48
#define ESP32S31_XTAL_FREQ_HZ                   40000000

/*
 * Interrupt source numbers (enum ordinals from IDF soc/interrupts.h).
 */
#define S31_ETS_USB_SERIAL_JTAG_INTR_SOURCE     2
#define S31_ETS_SDIO_HOST_INTR_SOURCE           3
#define S31_ETS_SPI2_INTR_SOURCE                4
#define S31_ETS_SPI3_INTR_SOURCE                5
#define S31_ETS_UART0_INTR_SOURCE               9
#define S31_ETS_UART1_INTR_SOURCE               10
#define S31_ETS_UART2_INTR_SOURCE               11
#define S31_ETS_UART3_INTR_SOURCE               12
#define S31_ETS_TG0_T0_INTR_SOURCE              25
#define S31_ETS_TG0_T1_INTR_SOURCE              26
#define S31_ETS_TG0_WDT_LEVEL_INTR_SOURCE       27
#define S31_ETS_TG1_T0_INTR_SOURCE              28
#define S31_ETS_TG1_T1_INTR_SOURCE              29
#define S31_ETS_TG1_WDT_LEVEL_INTR_SOURCE       30
#define S31_ETS_SYSTIMER_TARGET0_INTR_SOURCE    33
#define S31_ETS_SYSTIMER_TARGET1_INTR_SOURCE    34
#define S31_ETS_SYSTIMER_TARGET2_INTR_SOURCE    35
#define S31_ETS_AXI_PDMA_IN_CH0_INTR_SOURCE     48
#define S31_ETS_AXI_PDMA_OUT_CH0_INTR_SOURCE    51
#define S31_ETS_RSA_INTR_SOURCE                 54
#define S31_ETS_AES_INTR_SOURCE                 55
#define S31_ETS_SHA_INTR_SOURCE                 56
#define S31_ETS_ECC_INTR_SOURCE                 57
#define S31_ETS_ECDSA_INTR_SOURCE               58
#define S31_ETS_GPIO_INTR0_SOURCE               61
#define S31_ETS_FROM_CPU_INTR0_SOURCE           65
#define S31_ETS_FROM_CPU_INTR1_SOURCE           66
#define S31_ETS_FROM_CPU_INTR2_SOURCE           67
#define S31_ETS_FROM_CPU_INTR3_SOURCE           68
#define S31_ETS_MSPI_FLASH_INTR_SOURCE          95
#define S31_ETS_ETH_MAC_INTR_SOURCE             98
#define S31_ETS_LP_EFUSE_INTR_SOURCE            152

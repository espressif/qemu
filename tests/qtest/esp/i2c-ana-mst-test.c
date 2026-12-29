/*
 * QTest for the ESP32-S3 I2C Analog Master (i2c_ana_mst) controller.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "esp-qtest.h"

#define S3_I2C_ANA_MST_BASE    0x6000E000
#define S3_I2C0_CTRL           0x00
#define S3_I2C1_CTRL           0x04
#define S3_ANA_CONF0           0x40
#define S3_ANA_CONFIG          0x44
#define S3_ANA_CONFIG2         0x48

#define CTRL_WRITE             BIT(24)
#define CTRL_BUSY              BIT(25)
#define CTRL_ROM_FLAG          BIT(26)

#define ANA_CONF0_STOP_HIGH    BIT(2)
#define ANA_CONF0_STOP_LOW     BIT(3)
#define ANA_CONF0_BBPLL_DONE   BIT(24)

#define I2C_ULP_BLOCK          0x61
#define I2C_ULP_IR_RESETB_REG  0
#define I2C_ULP_DONE_REG       3
#define I2C_ULP_DONE_MASK      (BIT(0) | BIT(3))

#define I2C_BBPLL_BLOCK        0x66
#define I2C_BBPLL_STATUS_REG   8
#define I2C_BBPLL_DONE_MASK    (BIT(6) | BIT(7))

#define I2C_SAR_ADC_BLOCK      0x69

static uint32_t ana_ctrl_cmd(uint8_t block, uint8_t reg, uint8_t data,
                             bool write)
{
    return (uint32_t)block | ((uint32_t)reg << 8) | ((uint32_t)data << 16) |
           (write ? CTRL_WRITE : 0) | CTRL_ROM_FLAG;
}

static uint8_t ana_read_reg(QTestState *qts, uint32_t ctrl_off,
                            uint8_t block, uint8_t reg)
{
    uint32_t cmd = ana_ctrl_cmd(block, reg, 0, false);
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, ctrl_off, cmd);
    uint32_t val = esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, ctrl_off);

    g_assert_cmphex(val & CTRL_BUSY, ==, 0);
    g_assert_cmphex(val & ~0x00FF0000U, ==, cmd);
    return (val >> 16) & 0xFF;
}

static void ana_write_reg(QTestState *qts, uint32_t ctrl_off,
                          uint8_t block, uint8_t reg, uint8_t data)
{
    uint32_t cmd = ana_ctrl_cmd(block, reg, data, true);
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, ctrl_off, cmd);
    uint32_t val = esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, ctrl_off);

    g_assert_cmphex(val & CTRL_BUSY, ==, 0);
    g_assert_cmphex(val, ==, cmd);
}

static void test_s3_transactions(void)
{
    QTestState *qts = qtest_init("-machine esp32s3");

    /* Write via host 0 and read back through both host 0 and host 1. */
    ana_write_reg(qts, S3_I2C0_CTRL, I2C_SAR_ADC_BLOCK, 0, 0x5A);
    ana_write_reg(qts, S3_I2C1_CTRL, I2C_SAR_ADC_BLOCK, 1, 0xA5);

    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_SAR_ADC_BLOCK, 0),
                    ==, 0x5A);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C1_CTRL, I2C_SAR_ADC_BLOCK, 0),
                    ==, 0x5A);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_SAR_ADC_BLOCK, 1),
                    ==, 0xA5);

    /* Host 0 and host 1 latch their last transaction words independently. */
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_I2C0_CTRL),
                    ==, ana_ctrl_cmd(I2C_SAR_ADC_BLOCK, 1, 0xA5, false));
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_I2C1_CTRL),
                    ==, ana_ctrl_cmd(I2C_SAR_ADC_BLOCK, 0, 0x5A, false));

    /* A BUSY bit written by software clears immediately. */
    uint32_t with_busy = ana_ctrl_cmd(I2C_SAR_ADC_BLOCK, 2, 0x3C, true) |
                         CTRL_BUSY;
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_I2C0_CTRL, with_busy);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_I2C0_CTRL) &
                    CTRL_BUSY, ==, 0);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_SAR_ADC_BLOCK, 2),
                    ==, 0x3C);

    qtest_quit(qts);
}

static void test_s3_ocode_and_bbpll(void)
{
    QTestState *qts = qtest_init("-machine esp32s3");

    /*
     * Follow ESP-IDF's calibrate_ocode() sequence on I2C_ULP (0x61):
     * drive IR_RESETB low to reset calibration, then high to finish it.
     */
    ana_write_reg(qts, S3_I2C0_CTRL, I2C_ULP_BLOCK, I2C_ULP_IR_RESETB_REG, 0);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_ULP_BLOCK,
                                 I2C_ULP_DONE_REG) & I2C_ULP_DONE_MASK,
                    ==, 0);

    ana_write_reg(qts, S3_I2C0_CTRL, I2C_ULP_BLOCK, I2C_ULP_IR_RESETB_REG, 1);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_ULP_BLOCK,
                                 I2C_ULP_DONE_REG) & I2C_ULP_DONE_MASK,
                    ==, I2C_ULP_DONE_MASK);

    /* BBPLL status reports calibration end and lock. */
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_BBPLL_BLOCK,
                                 I2C_BBPLL_STATUS_REG) & I2C_BBPLL_DONE_MASK,
                    ==, I2C_BBPLL_DONE_MASK);

    /*
     * ANA_CONF0 keeps BBPLL_CAL_DONE asserted while preserving the
     * calibration start/stop control bits written by clk_ll_bbpll_*.
     */
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONF0, ANA_CONF0_STOP_LOW);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONF0),
                    ==, ANA_CONF0_STOP_LOW | ANA_CONF0_BBPLL_DONE);

    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONF0, ANA_CONF0_STOP_HIGH);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONF0),
                    ==, ANA_CONF0_STOP_HIGH | ANA_CONF0_BBPLL_DONE);

    /* ANA_CONFIG and ANA_CONFIG2 retain values written during RMW enable. */
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG, 0x00BFFFFF);
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG2, 0x0001FF44);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG),
                    ==, 0x00BFFFFF);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG2),
                    ==, 0x0001FF44);

    qtest_quit(qts);
}

static void test_s3_system_reset(void)
{
    QTestState *qts = qtest_init("-machine esp32s3");

    ana_write_reg(qts, S3_I2C0_CTRL, I2C_SAR_ADC_BLOCK, 0, 0x77);
    ana_write_reg(qts, S3_I2C0_CTRL, I2C_ULP_BLOCK, I2C_ULP_IR_RESETB_REG, 0);
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONF0, ANA_CONF0_STOP_HIGH);
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG, 0x12345678);
    esp_reg_writel(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG2, 0x87654321);

    esp_qtest_system_reset(qts);

    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_I2C0_CTRL),
                    ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONF0),
                    ==, ANA_CONF0_BBPLL_DONE);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG),
                    ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, S3_I2C_ANA_MST_BASE, S3_ANA_CONFIG2),
                    ==, 0);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_SAR_ADC_BLOCK, 0),
                    ==, 0);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_ULP_BLOCK,
                                 I2C_ULP_DONE_REG) & I2C_ULP_DONE_MASK,
                    ==, I2C_ULP_DONE_MASK);
    g_assert_cmphex(ana_read_reg(qts, S3_I2C0_CTRL, I2C_BBPLL_BLOCK,
                                 I2C_BBPLL_STATUS_REG) & I2C_BBPLL_DONE_MASK,
                    ==, I2C_BBPLL_DONE_MASK);

    qtest_quit(qts);
}

static void register_i2c_ana_mst_tests(void)
{
    if (qtest_has_machine("esp32s3")) {
        qtest_add_func("/esp/i2c_ana_mst/esp32s3/transactions",
                       test_s3_transactions);
        qtest_add_func("/esp/i2c_ana_mst/esp32s3/ocode_and_bbpll",
                       test_s3_ocode_and_bbpll);
        qtest_add_func("/esp/i2c_ana_mst/esp32s3/system_reset",
                       test_s3_system_reset);
    }
}

ESP_QTEST_SUITE(register_i2c_ana_mst_tests)

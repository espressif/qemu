/*
idf-build-file:
  dependencies:
    - unity
    - esp_eth
    - esp_event
*/
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_eth.h"
#include "esp_eth_mac_esp.h"
#include "esp_eth_phy.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "unity.h"

#define ETH_CONNECTED_BIT BIT0
#define ETH_STOPPED_BIT   BIT1

static EventGroupHandle_t s_eth_events;
static SemaphoreHandle_t s_rx_sem;
static uint8_t s_rx_buf[128];
static uint32_t s_rx_len;

void setUp(void) {}
void tearDown(void) {}

static void eth_event_handler(void *arg, esp_event_base_t base,
                              int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    (void)event_data;
    if (event_id == ETHERNET_EVENT_CONNECTED) {
        xEventGroupSetBits(s_eth_events, ETH_CONNECTED_BIT);
    } else if (event_id == ETHERNET_EVENT_STOP) {
        xEventGroupSetBits(s_eth_events, ETH_STOPPED_BIT);
    }
}

static esp_err_t eth_rx_cb(esp_eth_handle_t hdl, uint8_t *buffer,
                           uint32_t length, void *priv)
{
    (void)hdl;
    (void)priv;
    if (length >= 64 && buffer[12] == 0x88 && buffer[13] == 0xB5) {
        s_rx_len = length < sizeof(s_rx_buf) ? length : sizeof(s_rx_buf);
        memcpy(s_rx_buf, buffer, s_rx_len);
        xSemaphoreGive(s_rx_sem);
    }
    free(buffer);
    return ESP_OK;
}

static void test_emac_link_loopback_and_ptp(void)
{
    s_eth_events = xEventGroupCreate();
    s_rx_sem = xSemaphoreCreateBinary();
    TEST_ASSERT_NOT_NULL(s_eth_events);
    TEST_ASSERT_NOT_NULL(s_rx_sem);

    TEST_ESP_OK(esp_event_loop_create_default());
    TEST_ESP_OK(esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID,
                                           eth_event_handler, NULL));

    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_esp32_emac_config_t emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.reset_gpio_num = -1;

    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_config, &mac_config);
    TEST_ASSERT_NOT_NULL(mac);
    esp_eth_phy_t *phy = esp_eth_phy_new_generic(&phy_config);
    TEST_ASSERT_NOT_NULL(phy);

    esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth_handle = NULL;
    TEST_ESP_OK(esp_eth_driver_install(&eth_config, &eth_handle));

    bool loopback = true;
    TEST_ESP_OK(esp_eth_ioctl(eth_handle, ETH_CMD_S_PHY_LOOPBACK, &loopback));
    TEST_ESP_OK(esp_eth_update_input_path(eth_handle, eth_rx_cb, NULL));
    TEST_ESP_OK(esp_eth_start(eth_handle));

    EventBits_t bits = xEventGroupWaitBits(s_eth_events, ETH_CONNECTED_BIT,
                                           pdTRUE, pdTRUE, pdMS_TO_TICKS(5000));
    TEST_ASSERT_BITS(ETH_CONNECTED_BIT, ETH_CONNECTED_BIT, bits);

    eth_speed_t speed = ETH_SPEED_10M;
    eth_duplex_t duplex = ETH_DUPLEX_HALF;
    uint8_t mac_addr[6] = {0};
    TEST_ESP_OK(esp_eth_ioctl(eth_handle, ETH_CMD_G_SPEED, &speed));
    TEST_ESP_OK(esp_eth_ioctl(eth_handle, ETH_CMD_G_DUPLEX_MODE, &duplex));
    TEST_ESP_OK(esp_eth_ioctl(eth_handle, ETH_CMD_G_MAC_ADDR, mac_addr));
    TEST_ASSERT_EQUAL(ETH_DUPLEX_FULL, duplex);
    TEST_ASSERT_TRUE(speed == ETH_SPEED_100M || speed == ETH_SPEED_1000M);

    /* Transmit a 64-byte raw frame to our own MAC and verify loopback RX */
    uint8_t tx_frame[64];
    memset(tx_frame, 0, sizeof(tx_frame));
    memcpy(tx_frame, mac_addr, 6);
    memcpy(tx_frame + 6, mac_addr, 6);
    tx_frame[12] = 0x88;
    tx_frame[13] = 0xB5;
    for (size_t i = 14; i < sizeof(tx_frame); i++) {
        tx_frame[i] = (uint8_t)(0x40 + i);
    }

    s_rx_len = 0;
    TEST_ESP_OK(esp_eth_transmit(eth_handle, tx_frame, sizeof(tx_frame)));
    TEST_ASSERT_EQUAL(pdTRUE, xSemaphoreTake(s_rx_sem, pdMS_TO_TICKS(3000)));
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(sizeof(tx_frame), s_rx_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tx_frame, s_rx_buf, sizeof(tx_frame));

#if SOC_EMAC_IEEE1588V2_SUPPORTED
    /* Enable IEEE 1588v2 PTP clock and verify time advances */
    eth_mac_ptp_config_t ptp_cfg = ETH_MAC_ESP_PTP_DEFAULT_CONFIG();
    TEST_ESP_OK(esp_eth_mac_ptp_enable(mac, &ptp_cfg));

    eth_mac_time_t t_set = { .seconds = 1000, .nanoseconds = 123456 };
    eth_mac_time_t t0 = {0}, t1 = {0};
    TEST_ESP_OK(esp_eth_mac_set_ptp_time(mac, &t_set));
    TEST_ESP_OK(esp_eth_mac_get_ptp_time(mac, &t0));
    vTaskDelay(pdMS_TO_TICKS(50));
    TEST_ESP_OK(esp_eth_mac_get_ptp_time(mac, &t1));
    int64_t dt_ns = (int64_t)(t1.seconds - t0.seconds) * 1000000000LL +
                    (int64_t)(t1.nanoseconds - t0.nanoseconds);
    TEST_ASSERT_TRUE(dt_ns > 10000000LL);
    TEST_ESP_OK(esp_eth_mac_ptp_disable(mac));
#endif

    TEST_ESP_OK(esp_eth_stop(eth_handle));
    xEventGroupWaitBits(s_eth_events, ETH_STOPPED_BIT, pdTRUE, pdTRUE,
                        pdMS_TO_TICKS(2000));
    TEST_ESP_OK(esp_eth_driver_uninstall(eth_handle));
    TEST_ESP_OK(phy->del(phy));
    TEST_ESP_OK(mac->del(mac));
    TEST_ESP_OK(esp_event_loop_delete_default());
    vEventGroupDelete(s_eth_events);
    vSemaphoreDelete(s_rx_sem);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_emac_link_loopback_and_ptp);
    UNITY_END();
    fflush(stdout);
}

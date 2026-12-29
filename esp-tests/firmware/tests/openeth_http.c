/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_ETH_USE_OPENETH=y
  dependencies:
    - unity
    - esp_eth
    - esp_netif
    - esp_event
    - esp_http_client
    - mbedtls
*/
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_eth.h"
#include "esp_eth_mac_openeth.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth_phy.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "unity.h"

#define GOT_IP_BIT BIT0

static EventGroupHandle_t s_net_events;
static esp_eth_handle_t s_eth_handle;
static esp_eth_netif_glue_handle_t s_eth_glue;
static esp_netif_t *s_eth_netif;
static esp_eth_mac_t *s_mac;
static esp_eth_phy_t *s_phy;

static int s_http_port;
static int s_https_port;
static char s_ca_pem[2048];
static uint8_t s_resp_buf[9216];
static size_t s_resp_len;

void setUp(void) {}
void tearDown(void) {}

static void got_ip_handler(void *arg, esp_event_base_t base,
                           int32_t event_id, void *event_data)
{
    (void)arg;
    (void)base;
    (void)event_id;
    ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
    printf("OPENETH_GOT_IP ip=" IPSTR "\n", IP2STR(&event->ip_info.ip));
    xEventGroupSetBits(s_net_events, GOT_IP_BIT);
}

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data_len > 0) {
        size_t copy_len = (size_t)evt->data_len;
        if (s_resp_len + copy_len > sizeof(s_resp_buf)) {
            copy_len = sizeof(s_resp_buf) - s_resp_len;
        }
        memcpy(s_resp_buf + s_resp_len, evt->data, copy_len);
        s_resp_len += copy_len;
    }
    return ESP_OK;
}

static void read_uart_line(char *buf, size_t max_len)
{
    size_t pos = 0;
    while (pos + 1 < max_len) {
        int ch = fgetc(stdin);
        if (ch == EOF) {
            clearerr(stdin);
            vTaskDelay(1);
            continue;
        }
        if (ch == '\r') {
            continue;
        }
        if (ch == '\n') {
            break;
        }
        buf[pos++] = (char)ch;
    }
    buf[pos] = '\0';
}

static void read_host_server_config(void)
{
    printf("OPENETH_READY\n");
    fflush(stdout);

    char line[256];
    bool in_cert = false;
    size_t cert_pos = 0;

    while (true) {
        read_uart_line(line, sizeof(line));
        if (in_cert) {
            if (strcmp(line, "CERT_END") == 0) {
                s_ca_pem[cert_pos] = '\0';
                in_cert = false;
            } else {
                size_t n = strlen(line);
                if (cert_pos + n + 2 < sizeof(s_ca_pem)) {
                    memcpy(s_ca_pem + cert_pos, line, n);
                    cert_pos += n;
                    s_ca_pem[cert_pos++] = '\n';
                }
            }
            printf("ACK\n");
            fflush(stdout);
            continue;
        }
        if (strncmp(line, "HTTP ", 5) == 0) {
            s_http_port = atoi(line + 5);
        } else if (strncmp(line, "HTTPS ", 6) == 0) {
            s_https_port = atoi(line + 6);
        } else if (strcmp(line, "CERT_BEGIN") == 0) {
            in_cert = true;
            cert_pos = 0;
        } else if (strcmp(line, "GO") == 0) {
            break;
        }
        printf("ACK\n");
        fflush(stdout);
    }
}

static void init_openeth(void)
{
    s_net_events = xEventGroupCreate();
    TEST_ASSERT_NOT_NULL(s_net_events);

    TEST_ESP_OK(esp_netif_init());
    TEST_ESP_OK(esp_event_loop_create_default());

    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    s_eth_netif = esp_netif_new(&netif_cfg);
    TEST_ASSERT_NOT_NULL(s_eth_netif);

    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.autonego_timeout_ms = 100;
    s_mac = esp_eth_mac_new_openeth(&mac_cfg);
    TEST_ASSERT_NOT_NULL(s_mac);
    s_phy = esp_eth_phy_new_generic(&phy_cfg);
    TEST_ASSERT_NOT_NULL(s_phy);

    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(s_mac, s_phy);
    TEST_ESP_OK(esp_eth_driver_install(&eth_cfg, &s_eth_handle));

    s_eth_glue = esp_eth_new_netif_glue(s_eth_handle);
    TEST_ESP_OK(esp_netif_attach(s_eth_netif, s_eth_glue));
    TEST_ESP_OK(esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP,
                                           got_ip_handler, NULL));
    TEST_ESP_OK(esp_eth_start(s_eth_handle));

    EventBits_t bits = xEventGroupWaitBits(s_net_events, GOT_IP_BIT,
                                           pdTRUE, pdTRUE, pdMS_TO_TICKS(15000));
    TEST_ASSERT_BITS(GOT_IP_BIT, GOT_IP_BIT, bits);
}

static void perform_get_and_verify(const char *url, const char *cert_pem,
                                   size_t expected_len, const char *expected_exact)
{
    s_resp_len = 0;
    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = http_event_handler,
        .cert_pem = cert_pem,
        .timeout_ms = 15000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    TEST_ASSERT_NOT_NULL(client);
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    TEST_ESP_OK(err);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)expected_len, (uint32_t)s_resp_len);
    if (expected_exact != NULL) {
        TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_exact, s_resp_buf, expected_len);
    } else {
        for (size_t i = 0; i < expected_len; i++) {
            TEST_ASSERT_EQUAL_HEX8((uint8_t)((i * 31 + 17) & 0xFF), s_resp_buf[i]);
        }
    }
}

static void test_http_get_and_post(void)
{
    TEST_ASSERT_GREATER_THAN_INT(0, s_http_port);
    char url[96];

    snprintf(url, sizeof(url), "http://10.0.2.2:%d/hello", s_http_port);
    perform_get_and_verify(url, NULL, strlen("ESP_QEMU_LOCAL_HTTP_OK\n"),
                           "ESP_QEMU_LOCAL_HTTP_OK\n");

    snprintf(url, sizeof(url), "http://10.0.2.2:%d/large", s_http_port);
    perform_get_and_verify(url, NULL, 8192, NULL);

    uint8_t payload[256];
    for (size_t i = 0; i < sizeof(payload); i++) {
        payload[i] = (uint8_t)((i * 11 + 3) & 0xFF);
    }
    snprintf(url, sizeof(url), "http://10.0.2.2:%d/echo", s_http_port);
    s_resp_len = 0;
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .event_handler = http_event_handler,
        .timeout_ms = 15000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    TEST_ASSERT_NOT_NULL(client);
    TEST_ESP_OK(esp_http_client_set_post_field(client, (const char *)payload, sizeof(payload)));
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    TEST_ESP_OK(err);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_UINT32(sizeof(payload), (uint32_t)s_resp_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, s_resp_buf, sizeof(payload));
}

static void test_https_get_verified(void)
{
    TEST_ASSERT_GREATER_THAN_INT(0, s_https_port);
    TEST_ASSERT_TRUE(strlen(s_ca_pem) > 0);
    char url[96];

    snprintf(url, sizeof(url), "https://10.0.2.2:%d/hello", s_https_port);
    perform_get_and_verify(url, s_ca_pem, strlen("ESP_QEMU_LOCAL_HTTP_OK\n"),
                           "ESP_QEMU_LOCAL_HTTP_OK\n");

    snprintf(url, sizeof(url), "https://10.0.2.2:%d/large", s_https_port);
    perform_get_and_verify(url, s_ca_pem, 8192, NULL);
}

void app_main(void)
{
    init_openeth();
    read_host_server_config();

    UNITY_BEGIN();
    RUN_TEST(test_http_get_and_post);
    RUN_TEST(test_https_get_verified);
    UNITY_END();
    fflush(stdout);
}

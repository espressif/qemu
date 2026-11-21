/*
idf-build-file:
  dependencies:
    - unity
    - nvs_flash
    - mbedtls
*/
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_random.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "psa/crypto.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_nvs_flash_rw(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        TEST_ESP_OK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    TEST_ESP_OK(err);

    nvs_handle_t h = 0;
    TEST_ESP_OK(nvs_open("smoke", NVS_READWRITE, &h));
    TEST_ESP_OK(nvs_set_u32(h, "counter", 0x12345678));
    TEST_ESP_OK(nvs_commit(h));
    nvs_close(h);

    uint32_t val = 0;
    TEST_ESP_OK(nvs_open("smoke", NVS_READONLY, &h));
    TEST_ESP_OK(nvs_get_u32(h, "counter", &val));
    nvs_close(h);
    TEST_ASSERT_EQUAL_HEX32(0x12345678, val);
}

static void test_sha256_and_trng(void)
{
    static const uint8_t expected_abc[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad,
    };
    uint8_t digest[32] = {0};
    size_t digest_len = 0;

    TEST_ASSERT_EQUAL(PSA_SUCCESS, psa_crypto_init());
    TEST_ASSERT_EQUAL(
        PSA_SUCCESS,
        psa_hash_compute(PSA_ALG_SHA_256, (const uint8_t *)"abc", 3,
                         digest, sizeof(digest), &digest_len));
    TEST_ASSERT_EQUAL_UINT32(32, (uint32_t)digest_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(expected_abc, digest, sizeof(expected_abc));

    uint32_t r[4] = {0};
    esp_fill_random(r, sizeof(r));
    TEST_ASSERT_NOT_EQUAL(0, r[0] | r[1] | r[2] | r[3]);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nvs_flash_rw);
    RUN_TEST(test_sha256_and_trng);
    UNITY_END();
    fflush(stdout);
}

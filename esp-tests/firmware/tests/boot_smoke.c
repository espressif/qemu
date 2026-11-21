#include <inttypes.h>
#include <stdio.h>

#include "esp_chip_info.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void app_main(void)
{
    esp_chip_info_t info;
    esp_chip_info(&info);

    TickType_t t0 = xTaskGetTickCount();
    vTaskDelay(pdMS_TO_TICKS(50));
    TickType_t t1 = xTaskGetTickCount();
    uint32_t dt_ms = (uint32_t)((t1 - t0) * portTICK_PERIOD_MS);

    printf("BOOT_SMOKE target=%s cores=%d rev=%d.%d dt_ms=%" PRIu32 "\n",
           CONFIG_IDF_TARGET, info.cores, info.revision / 100, info.revision % 100, dt_ms);
    if (dt_ms >= 30) {
        printf("BOOT_SMOKE_PASS\n");
    } else {
        printf("BOOT_SMOKE_FAIL dt_ms=%" PRIu32 "\n", dt_ms);
    }
    fflush(stdout);
}

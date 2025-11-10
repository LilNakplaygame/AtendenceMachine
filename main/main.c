#include "pn532.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "MAIN";

int app_main(void)
{
    ESP_LOGI(TAG, "Initializing PN532 NFC reader...");

    // Khởi tạo PN532
    esp_err_t ret = pn532_i2c_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to initialize PN532: %s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "Please check hardware connections and try again");
        return -1;
    }

    // Đợi thêm thời gian sau khi init thành công
    vTaskDelay(pdMS_TO_TICKS(100));

    // Đọc phiên bản firmware
    uint32_t ver;
    ret = pn532_i2c_get_firmware_version(&ver);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to get firmware version: %s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "PN532 may be connected but not responding properly");
        return -1;
    }

    ESP_LOGI(TAG, "PN532 Firmware version: %d.%d", (int)((ver >> 16) & 0xFF), (int)((ver >> 8) & 0xFF));
    ESP_LOGI(TAG, "NFC reader initialized successfully!");

    return 0;
}
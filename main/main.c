#include <stdio.h>
#include "esp_log.h"
#include "inc/as608.h"
#include "inc/uart.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define TAG "AS608_TEST"
#define AS608_UART UART_NUM_2

void app_main(void)
{
    // Khởi tạo UART cho AS608
    uart_init(AS608_UART, 17, 16, 57600);
      ESP_LOGI(TAG, "UART initialized for AS608");

    while (1) {
        ESP_LOGI(TAG, "🟢 Place your finger to ENROLL (2 scans)");

        // Scan 1
        while (as608_get_image() != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(5000));
        }
        ESP_LOGI(TAG, "✅ Captured (1st)");
        vTaskDelay(pdMS_TO_TICKS(1000));

        if (as608_image2Tz(0x01) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to convert (1st)");
            continue;
        }

        // Scan 2
        ESP_LOGI(TAG, "⬆️ Lift and place again");
        vTaskDelay(pdMS_TO_TICKS(1500));

        while (as608_get_image() != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        ESP_LOGI(TAG, "✅ Captured (2nd)");
        vTaskDelay(pdMS_TO_TICKS(1000));

        if (as608_image2Tz(0x02) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to convert (2nd)");
            continue;
        }

        // Tạo model
        if (as608_regModel() != ESP_OK) {
            ESP_LOGE(TAG, "❌ Failed to create model");
            continue;
        }

        // Lưu model
        if (as608_store(0x0005) != ESP_OK) {
            ESP_LOGE(TAG, "❌ Failed to store template");
            continue;
        }

        ESP_LOGI(TAG, "🎉 Stored to ID = %d", 0x0005);

        vTaskDelay(pdMS_TO_TICKS(2000));

        // --------- Vòng kiểm tra ----------
        ESP_LOGI(TAG, "🔎 Now place your finger to SEARCH");

        while (as608_get_image() != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(1000   ));
        }

        if (as608_image2Tz(1) != ESP_OK) {
            ESP_LOGE(TAG, "❌ Failed to convert for search");
            continue;
        }

        uint16_t id, score;
        esp_err_t ret = as608_search(&id, &score);
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "✅ Match! ID = %d, Score = %d", id, score);
        } else {
            ESP_LOGW(TAG, "❌ No match or error");
        }

        // Nghỉ 2s trước khi lặp lại
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
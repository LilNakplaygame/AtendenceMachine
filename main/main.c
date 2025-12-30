#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_event.h"

#include "app.h"

static const char *TAG = "MAIN";

void app_main(void)
{
    esp_log_level_set("*", ESP_LOG_DEBUG);
    ESP_LOGI(TAG, "Startup...");

    if (app_init() != ESP_OK)
    {
        ESP_LOGE(TAG, "Application Init Failed!");
        // Có thể restart hoặc vào chế độ safe mode tại đây nếu cần
        return;
    }

    ESP_LOGI(TAG, "Application Started Successfully.");
}

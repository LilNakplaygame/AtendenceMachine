// #include "pn532_freertos.h"
#include "esp_log.h"
#include "app_logic.h"

static const char *TAG = "MAIN";

void app_main(void)
{
    ESP_LOGI(TAG, "==== APP MAIN START ====");

    // Initialize all system components through app_logic API
    app_logic_system_init();

    ESP_LOGI(TAG, "System initialization completed");

    // Optional: PN532 NFC module (currently disabled)
    // TaskHandle_t Pn532TaskHandle = NULL;
    // xTaskCreate(pn532_task, "PN532", 4800, NULL, 0, &Pn532TaskHandle);
}
#include "app.h"
#include "Prompt.h"
#include "SDcard.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void app_main(void)
{
    // 1. Khởi tạo các module cơ sở (WiFi, SD Card, etc...)
    app_init();
    // vTaskDelay(pdMS_TO_TICKS(1000));
    // prompt_content();
    // SDcard_list("/sdcard");
}

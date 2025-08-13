#include "pn532_freertos.h"
#include "as608.h"
#include "uart.h"
#include "esp_log.h"

static const char *TAG = "AS608_DEMO";

void As608Task(void* pvParameters)
{
    esp_log_level_set("*", ESP_LOG_WARN);
    esp_err_t ret;
    uart_init(AS608_UART, UART_TX_PIN, UART_RX_PIN, UART_BAUD_RATE);
    as608_init(AS608_SEC_LEVEL, AS608_ADDR, AS608_DATA_PACKET_SIZE, AS608_BAUD_SETTTING);
    int finger_id;
    uint16_t search_id;
    uint16_t match_score;
    ESP_LOGW(TAG, "Xoa toan bo");
    ret = as608_empty();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi xoa");
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    for (int i = 0; i < 20; i++)
    {
        ESP_LOGW(TAG, "Them ngon tay thu: %d", i + 1);
        while (1)
        {
            ESP_LOGW(TAG, "Dat ngon tay lan 1");
            ret = as608_get_image();
            vTaskDelay(pdMS_TO_TICKS(500));
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko lay dc van tay");
                continue;
            }
            ret = as608_image2Tz(1);
            vTaskDelay(pdMS_TO_TICKS(200));
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko tao dc van tay");
                continue;
            }
            ESP_LOGW(TAG, "Lan thu 1 thanh cong");
            ESP_LOGW(TAG, "Dat ngon tay lan 2");
            ret = as608_get_image();
            vTaskDelay(pdMS_TO_TICKS(500));
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko lay dc van tay");
                continue;
            }
            ret = as608_image2Tz(2);
            vTaskDelay(pdMS_TO_TICKS(200));
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko tao dc van tay");
                continue;
            }
            ESP_LOGW(TAG, "Lan thu 2 thanh cong");
            break;
        }
        ret = as608_regModel();
        vTaskDelay(pdMS_TO_TICKS(300));
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Loi khi gop 2 lan van tay");
            i--;
            continue;
        }
        ESP_LOGW(TAG, "Gop 2 van tay thanh cong");
        finger_id = as608_find_empty_id();
        vTaskDelay(pdMS_TO_TICKS(100));
        ret = as608_store(1, finger_id);
        vTaskDelay(pdMS_TO_TICKS(400));
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Loi khi luu van tay");
            continue;
        }
        ESP_LOGW(TAG, "Luu van tay thanh cong id = %d", finger_id);
    }
    while (1)
    {
        ESP_LOGW(TAG, "Dat ngon tay de tim kiem");
        ret = as608_get_image();
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Loi ko lay dc van tay");
            continue;
        }
        ret = as608_image2Tz(1);
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Loi ko tao dc van tay");
            continue;
        }
        ret = as608_search(1, 0, 100, &search_id, &match_score);
        vTaskDelay((pdMS_TO_TICKS(400)));
        if (ret == ESP_OK)
        {
            ESP_LOGW(TAG, "Tim thay id = %d, matchscore = %d", search_id, match_score);
        }
        else
        {
            ESP_LOGE(TAG, "Loi hoac ko tim thay");
        }
        vTaskDelay((pdMS_TO_TICKS(2500)));
    }
}


void app_main(void)
{
    // TaskHandle_t As608TaskHandle = NULL;
    // xTaskCreate(As608Task, "AS608", 4800, NULL, 0, &As608TaskHandle);

    TaskHandle_t Pn532TaskHandle = NULL;
    xTaskCreate(pn532_task, "PN532", 4800, NULL, 0, &Pn532TaskHandle);
}
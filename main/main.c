// #include "pn532_freertos.h"
#include "uart.h"
#include "as608.h"
#include "gpio.h"
#include "wifi_station.h"
#include "http_client.h"
#include "cJSON.h"
#include "esp_log.h"

#define BIT_SEARCH 1 << 0
#define BIT_ENROLL 1 << 1
#define BIT_EMPTY 1 << 2

static const char *TAG = "AS608_DEMO";

EventGroupHandle_t app_events;
QueueHandle_t search_queue;
TaskHandle_t search_task_handle = NULL;

typedef struct
{
    uint16_t id;
    uint16_t score;
} finger_data;

void ui_task(void *pvParameters)
{
    while (1)
    {
        if (gpio_search_ready())
        {
            xEventGroupSetBits(app_events, BIT_SEARCH);
        }
        if (gpio_enroll_ready())
        {
            xEventGroupSetBits(app_events, BIT_ENROLL);
        }
        if (gpio_empty_ready())
        {
            xEventGroupSetBits(app_events, BIT_EMPTY);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void enroll_finger_task(void *pvParameters)
{
    esp_err_t ret;
    uint finger_id;
    while (1)
    {
        xEventGroupWaitBits(app_events, BIT_ENROLL, pdTRUE, pdFALSE, portMAX_DELAY);
        vTaskSuspend(search_task_handle);
        while (1)
        {
            ESP_LOGW(TAG, "Dat ngon tay lan 1");
            ret = as608_get_image();
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko lay dc van tay");
                continue;
            }
            ret = as608_image2Tz(1);
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko tao dc van tay");
                continue;
            }
            ESP_LOGW(TAG, "Lan thu 1 thanh cong");
            ESP_LOGW(TAG, "Dat ngon tay lan 2");
            ret = as608_get_image();
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko lay dc van tay");
                continue;
            }
            ret = as608_image2Tz(2);
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi ko tao dc van tay");
                continue;
            }
            ESP_LOGW(TAG, "Lan thu 2 thanh cong");
            ret = as608_regModel();
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi khi gop 2 lan van tay");
                continue;
            }
            ESP_LOGW(TAG, "Gop 2 van tay thanh cong");
            finger_id = as608_find_empty_id();
            ret = as608_store(1, finger_id);
            if (ret != ESP_OK)
            {
                ESP_LOGE(TAG, "Loi khi luu van tay");
                continue;
            }
            ESP_LOGW(TAG, "Luu van tay thanh cong id = %d", finger_id);
            break;
        }
        vTaskResume(search_task_handle);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

void search_finger_task(void *pvParameters)
{
    esp_err_t ret;
    uint16_t search_id;
    uint16_t match_score;
    while (1)
    {
        xEventGroupWaitBits(app_events, BIT_SEARCH, pdTRUE, pdFALSE, portMAX_DELAY);
        ESP_LOGW(TAG, "Dat ngon tay de tim kiem");
        ret = as608_get_image();
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Loi ko lay dc van tay");
            continue;
        }
        ret = as608_image2Tz(1);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Loi ko tao dc van tay");
            continue;
        }
        ret = as608_search(1, 0, 100, &search_id, &match_score);
        if (ret == ESP_OK)
        {
            ESP_LOGW(TAG, "Tim thay id = %d, matchscore = %d", search_id, match_score);
            finger_data data =
                {
                    .id = search_id,
                    .score = match_score};
            xQueueSend(search_queue, &data, pdMS_TO_TICKS(100));
        }
        else
        {
            ESP_LOGE(TAG, "Loi hoac ko tim thay");
        }
        vTaskDelay((pdMS_TO_TICKS(100)));
    }
}

void empty_finger_task(void *pvParameters)
{
    esp_err_t ret;
    while (1)
    {
        xEventGroupWaitBits(app_events, BIT_EMPTY, pdTRUE, pdFALSE, portMAX_DELAY);
        ret = as608_empty();
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Loi khi xoa");
        }
        else
        {
            ESP_LOGW(TAG, "Xoa toan bo");
        }
        vTaskDelay(pdMS_TO_TICKS(300));
    }
}

void http_post_task(void *pvParameters)
{
    esp_err_t ret;
    finger_data data;
    while (1)
    {
        if (xQueueReceive(search_queue, &data, portMAX_DELAY))
        {
            cJSON *js = cJSON_CreateObject();
            int id = data.id;
            cJSON_AddNumberToObject(js, "mssv", id);
            char *json_str = cJSON_PrintUnformatted(js);
            ret = http_client_post(json_str);
            cJSON_free(json_str);
            cJSON_Delete(js);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void app_main(void)
{
    esp_log_level_set("*", ESP_LOG_WARN);
    gpio_init();
    uart_init(AS608_UART, UART_TX_PIN, UART_RX_PIN, UART_BAUD_RATE);
    as608_init(AS608_SEC_LEVEL, AS608_ADDR, AS608_DATA_PACKET_SIZE, AS608_BAUD_SETTTING);
    wifi_init_sta();
    http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);

    app_events = xEventGroupCreate();
    search_queue = xQueueCreate(5, sizeof(finger_data));

    xTaskCreate(ui_task, "UI task", 2048, NULL, 5, NULL);
    xTaskCreate(enroll_finger_task, "Enroll finger", 2048, NULL, 5, NULL);
    xTaskCreate(search_finger_task, "Search finger", 2048, NULL, 5, &search_task_handle);
    xTaskCreate(empty_finger_task, "Empty task", 2048, NULL, 5, NULL);
    xTaskCreate(http_post_task, "HTTPS post", 1024, NULL, 5, NULL);

    // TaskHandle_t Pn532TaskHandle = NULL;
    // xTaskCreate(pn532_task, "PN532", 4800, NULL, 0, &Pn532TaskHandle);
}
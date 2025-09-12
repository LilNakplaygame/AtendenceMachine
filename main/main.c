// #include "pn532_freertos.h"
#include "uart.h"
#include "as608.h"
#include "gpio.h"
#include "wifi_station.h"
#include "http_client.h"
#include "cJSON.h"
#include "esp_log.h"

#define MAX_ENROLL_RETRY 3
#define ENROLL_WAIT_IRQ_MS 5000

static const char *TAG = "AS608_DEMO";

EventGroupHandle_t app_events;
QueueHandle_t search_queue;
TaskHandle_t search_task_handle = NULL;

typedef struct
{
    uint16_t id;
    uint16_t score;
} finger_data;

typedef enum
{
    STATE_SEARCH,
    STATE_ENROLL,
    STATE_EMPTY
} finger_state_t;

esp_err_t do_enroll(void)
{
    esp_err_t ret;
    uint finger_id;
    ESP_LOGW(TAG, "Dat ngon tay lan 1");
    ret = as608_get_image();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi ko lay dc van tay");
        return ret;
    }
    ret = as608_image2Tz(1);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi ko tao dc van tay");
        return ret;
    }
    ESP_LOGW(TAG, "Lan thu 1 thanh cong");
    ESP_LOGW(TAG, "Dat ngon tay lan 2");
    ret = as608_get_image();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi ko lay dc van tay");
        return ret;
    }
    ret = as608_image2Tz(2);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi ko tao dc van tay");
        return ret;
    }
    ESP_LOGW(TAG, "Lan thu 2 thanh cong");
    ret = as608_regModel();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi gop 2 lan van tay");
        return ret;
    }
    ESP_LOGW(TAG, "Gop 2 van tay thanh cong");
    finger_id = as608_find_empty_id();
    ret = as608_store(1, finger_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi luu van tay");
        return ret;
    }
    ESP_LOGW(TAG, "Luu van tay thanh cong id = %d", finger_id);
    return ESP_OK;
}

esp_err_t do_search(finger_data *out)
{
    uint16_t search_id, match_score;
    esp_err_t ret;
    ESP_LOGW(TAG, "Dat ngon tay de tim kiem");
    ret = as608_get_image();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi ko lay dc van tay");
        return ret;
    }
    ret = as608_image2Tz(1);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi ko tao dc van tay");
        return ret;
    }
    ret = as608_search(1, 0, 100, &search_id, &match_score);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi ko tim thay");
        return ret;
    }
    out->id = search_id;
    out->score = match_score;
    ESP_LOGW(TAG, "Tim thay van tay %d", out->id);
    return ESP_OK;
}

esp_err_t do_empty(void)
{
    esp_err_t ret;
    xEventGroupWaitBits(app_events, BIT_EMPTY, pdTRUE, pdFALSE, portMAX_DELAY);
    ret = as608_empty();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi xoa");
        return ret;
    }
    ESP_LOGW(TAG, "Xoa toan bo");
    return ESP_OK;
}

void finger_task(void *pvParameters)
{
    esp_err_t ret;
    finger_state_t state = STATE_SEARCH;
    while (1)
    {
        EventBits_t bits = xEventGroupWaitBits(app_events, BIT_ENROLL | BIT_EMPTY | BIT_IRQ, pdTRUE, pdFALSE, portMAX_DELAY);
        if (bits & BIT_ENROLL)
        {
            state = STATE_ENROLL;
            for (int i = 0; i < MAX_ENROLL_RETRY; i++)
            {
                ESP_LOGI(TAG, "Dat ngon tay lan thu %d", i + 1);
                bits = xEventGroupWaitBits(app_events, BIT_IRQ, pdTRUE, pdFALSE, pdMS_TO_TICKS(ENROLL_WAIT_IRQ_MS));
                if (!(bits & BIT_IRQ))
                {
                    ESP_LOGW(TAG, "Het thoi gian dang ki");
                    break;
                }
                ret = do_enroll();
                if (ret == ESP_OK)
                {
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(2000));
            }
            xEventGroupClearBits(app_events, BIT_IRQ);
            vTaskDelay(pdMS_TO_TICKS(5000));
            state = STATE_SEARCH;
        }
        if (bits & BIT_EMPTY)
        {
            state = STATE_EMPTY;
            do_empty();
            state = STATE_SEARCH;
        }

        if ((bits & BIT_IRQ) && state == STATE_SEARCH)
        {
            finger_data tmp;
            ret = do_search(&tmp);
            if (ret == ESP_OK)
            {
                xQueueSend(search_queue, &tmp, portMAX_DELAY);
            }
        }
    }
}

void http_post_task(void *pvParameters)
{
    esp_err_t ret;
    finger_data data;
    finger_data buffer[20];
    int count = 0;
    TickType_t last_time = xTaskGetTickCount();
    while (1)
    {
        if (xQueueReceive(search_queue, &data, pdMS_TO_TICKS(5000)))
        {
            buffer[count++] = data;
        }
        if ((count > 0 && (xTaskGetTickCount() - last_time) >= pdMS_TO_TICKS(5000)) || count >= 20)
        {
            http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
            cJSON *js_array = cJSON_CreateArray();
            for (int i = 0; i < count; i++)
            {
                cJSON *js = cJSON_CreateObject();
                int id = buffer[i].id;
                cJSON_AddNumberToObject(js, "mssv", id);
                cJSON_AddItemToArray(js_array, js);
            }
            char *json_str = cJSON_PrintUnformatted(js_array);
            ret = http_client_post(json_str);
            cJSON_free(json_str);
            cJSON_Delete(js_array);
            count = 0;
            last_time = xTaskGetTickCount();
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void app_main(void)
{
    ESP_LOGI("APP", "==== APP MAIN START ====");
    app_events = xEventGroupCreate();
    search_queue = xQueueCreate(20, sizeof(finger_data));
    // esp_log_level_set("*", ESP_LOG_WARN);
    gpio_init(app_events);
    uart_init(AS608_UART, UART_TX_PIN, UART_RX_PIN, UART_BAUD_RATE);
    as608_init(AS608_SEC_LEVEL, AS608_ADDR, AS608_DATA_PACKET_SIZE, AS608_BAUD_SETTTING);
    wifi_init_sta();
    xTaskCreate(finger_task, "Finger task", 4096, NULL, 5, NULL);
    xTaskCreate(http_post_task, "HTTPS post", 4096, NULL, 5, NULL);

    // TaskHandle_t Pn532TaskHandle = NULL;
    // xTaskCreate(pn532_task, "PN532", 4800, NULL, 0, &Pn532TaskHandle);
}
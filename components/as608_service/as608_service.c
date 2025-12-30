/**
 * @file as608_service.c
 * @brief Implementation of AS608 Service Workflows (Simplified)
 */

#include "as608_service.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "AS608_SVC";
static as608_event_cb_t s_event_cb = NULL;

/* Helper to invoke callback safely */
static void dispatch_event(as608_event_t evt, uint16_t data)
{
    if (s_event_cb)
    {
        s_event_cb(evt, data);
    }
}

esp_err_t as608_service_init(as608_service_config_t *config)
{
    // Cho phép config là NULL nếu không cần callback
    if (config == NULL)
    {
        ESP_LOGE(TAG, "Service config cannot be NULL");
        return ESP_ERR_INVALID_ARG;
    }
    s_event_cb = config->event_handler;
    // Gọi hàm init đơn giản của driver (không tham số)
    return as608_init(&config->drv_config);
}

void as608_service_deinit(void)
{
    as608_deinit();
    s_event_cb = NULL;
}

esp_err_t as608_service_enroll(uint16_t *enrolled_id, uint32_t timeout_ms)
{
    esp_err_t ret;
    uint16_t free_id = 0;

    dispatch_event(AS608_EVT_PROCESSING, 0);

    ret = as608_get_next_free_id(&free_id);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Library full or error reading index");
        dispatch_event(AS608_EVT_ENROLL_FAIL, 0);
        return ret;
    }
    ESP_LOGI(TAG, "Starting enrollment for ID: %d", free_id);

    dispatch_event(AS608_EVT_WAIT_FINGER, 1);

    ret = as608_enroll_finger(free_id, timeout_ms);

    if (ret == ESP_OK)
    {
        // --- SỬA Ở ĐÂY: Tự cập nhật giá trị cho con trỏ output ---
        if (enrolled_id != NULL)
        {
            *enrolled_id = free_id;
        }

        ESP_LOGI(TAG, "Enroll Service Success! ID: %d", free_id);
        dispatch_event(AS608_EVT_ENROLL_SUCCESS, free_id);
    }
    else
    {
        ESP_LOGW(TAG, "Enroll Service Failed: %s", esp_err_to_name(ret));
        dispatch_event(AS608_EVT_ENROLL_FAIL, 0);
    }

    return ret;
}

esp_err_t as608_service_search(as608_finger_data_t *result, uint32_t timeout_ms)
{
    esp_err_t ret;

    if (timeout_ms > 500)
    {
        dispatch_event(AS608_EVT_WAIT_FINGER, 0);
    }

    ret = as608_search_finger(result, timeout_ms);

    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Match Found ID: %d, Score: %d", result->id, result->score);
        dispatch_event(AS608_EVT_MATCH_FOUND, result->id);
    }
    else if (ret == ESP_ERR_NOT_FOUND)
    {
        ESP_LOGW(TAG, "Finger detected but not matched");
        dispatch_event(AS608_EVT_MATCH_FAIL, 0);
    }
    else if (ret == ESP_ERR_TIMEOUT)
    {
    }
    else
    {
        ESP_LOGE(TAG, "Match Error: %d", ret);
        dispatch_event(AS608_EVT_MATCH_FAIL, 0);
    }

    return ret;
}

esp_err_t as608_service_delete_id(uint16_t id)
{
    ESP_LOGI(TAG, "Deleting ID: %d", id);
    return as608_delete_id(id);
}

esp_err_t as608_service_factory_reset(void)
{
    ESP_LOGW(TAG, "Performing Factory Reset (Empty Library)");
    return as608_delete_all();
}
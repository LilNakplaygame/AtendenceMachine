#include "data_sync.h"
#include "esp_log.h"
#include <string.h>
#include <stdlib.h>

#include "http_client_.h"
#include "Sheet.h"

static const char *TAG = "Data_Sync";

static bool data_sync_post(char *post_data)
{
    ESP_LOGI(TAG, "Posting: %s", post_data);

    char response_buf[512];
    memset(response_buf, 0, sizeof(response_buf));

    // Gọi module HTTP Client để gửi POST
    esp_err_t err = _http_client_post(post_data, response_buf, sizeof(response_buf));

    if (err == ESP_OK)
    {
        if (strstr(response_buf, "success") != NULL || strstr(response_buf, "Success") != NULL)
        {
            ESP_LOGI(TAG, ">> Server OK. Data synced.");
            return true; // Trả về true để Sheet.c biết là gửi xong và xóa file
        }
        else
        {
            ESP_LOGW(TAG, ">> Server received but returned error: %s", response_buf);
            return false; // Trả về false để Sheet.c KHÔNG xóa file (gửi lại sau)
        }
    }
    else
    {
        ESP_LOGE(TAG, ">> Network Transport failed: %s", esp_err_to_name(err));
    }

    return false;
}

esp_err_t data_sync_execute_process(void)
{
    ESP_LOGI(TAG, "Starting Data Sync Process...");

    esp_err_t err_action = Sheet_PostNewAction(data_sync_post);

    if (err_action != ESP_OK)
    {
        ESP_LOGD(TAG, "No pending actions or sync incomplete.");
    }
    else
    {
        ESP_LOGI(TAG, "Action Sync Completed.");
    }

    esp_err_t err_log = Sheet_PostNewLog(data_sync_post);

    if (err_log != ESP_OK)
    {
        ESP_LOGD(TAG, "No pending logs or sync incomplete.");
    }
    else
    {
        ESP_LOGI(TAG, "Log Sync Completed.");
    }

    return ESP_OK;
}
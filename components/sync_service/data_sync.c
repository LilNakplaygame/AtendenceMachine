#include "data_sync.h"
#include "esp_log.h"
#include <string.h>
#include <stdlib.h>

#include "http_client_.h"
#include "Sheet.h"

static const char *TAG = "Data_Sync";

esp_err_t data_sync_execute_process(void)
{
    ESP_LOGI(TAG, "Starting Data Sync Process...");

    esp_err_t err_action = Sheet_PostNewAction(http_client_post_single_log);

    if (err_action != ESP_OK)
    {
        ESP_LOGD(TAG, "No pending actions or sync incomplete.");
    }
    else
    {
        ESP_LOGI(TAG, "Action Sync Completed.");
    }

    esp_err_t err_log = Sheet_PostNewLog_Batch(http_client_post_logs_batch);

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
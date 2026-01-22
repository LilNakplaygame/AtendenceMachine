#include "data_sync.h"
#include "esp_log.h"
#include <string.h>
#include <stdlib.h>

// Modules
#include "http_client_.h"
#include "littlefs_loggers.h"
#include "Sheet.h"
#include "cJSON.h"

static const char *TAG = "Data_Sync_Core";
#define SYNC_BUFFER_SIZE (8 * 1024)

// Struct hỗ trợ đóng gói JSON
typedef struct
{
    char *buffer;
    size_t max_len;
    size_t current_len;
    bool is_first;
    bool overflow;
} json_build_ctx_t;

// Callback ghép chuỗi JSON
static bool log_to_json_array_cb(const char *json_line, void *ctx_void)
{
    json_build_ctx_t *ctx = (json_build_ctx_t *)ctx_void;
    size_t line_len = strlen(json_line);
    size_t needed = line_len + (ctx->is_first ? 0 : 1);

    if (ctx->current_len + needed >= ctx->max_len - 2)
    {
        ctx->overflow = true;
        return false;
    }

    if (!ctx->is_first)
    {
        strcat(ctx->buffer, ",");
        ctx->current_len++;
    }

    strcat(ctx->buffer, json_line);
    ctx->current_len += line_len;
    ctx->is_first = false;
    return true;
}

static bool data_sync_post(char *post_data)
{
    printf("post data: %s\n", post_data);
    _http_client_init();

    char response_buf[256];
    memset(response_buf, 0, sizeof(response_buf));

    esp_err_t err = _http_client_post(post_data, response_buf, sizeof(response_buf));

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "HTTP OK. Server response: %s", response_buf);
        if (strstr(response_buf, "success") != NULL)
        {
            ESP_LOGI(TAG, ">> Data synced CONFIRMED. Clearing local storage.");
            return true;
        }
        else
        {
            ESP_LOGE(TAG, ">> Server reported ERROR! Logs will NOT be deleted.");
            return false;
        }
    }
    else
    {
        ESP_LOGE(TAG, ">> Transport failed: %s", esp_err_to_name(err));
    }
    return false;
}

esp_err_t data_sync_execute_process(void)
{
    esp_err_t err = Sheet_PostNewAction(data_sync_post);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "sync new action failed");
        return err;
    }
    err = Sheet_PostNewLog(data_sync_post);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "sync log failed");
    }
    return err;
}
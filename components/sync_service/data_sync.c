#include "data_sync.h"
#include "esp_log.h"
#include <string.h>
#include <stdlib.h>

// Modules
#include "http_client_.h"
#include "littlefs_loggers.h"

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

esp_err_t data_sync_execute_process(void)
{
    esp_err_t err = ESP_OK;
    char *json_buf = NULL;
    uint32_t count = 0;

    // 1. Kiểm tra có dữ liệu không
    littlefs_loggers_get_count(&count);
    if (count == 0)
    {
        ESP_LOGI(TAG, "No logs to sync.");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Preparing to sync %lu records...", count);

    // 2. Cấp phát bộ nhớ
    json_buf = (char *)calloc(1, SYNC_BUFFER_SIZE);
    if (!json_buf)
    {
        ESP_LOGE(TAG, "OOM: Failed to allocate buffer");
        return ESP_ERR_NO_MEM;
    }

    // 3. Ghép JSON
    json_build_ctx_t ctx = {
        .buffer = json_buf,
        .max_len = SYNC_BUFFER_SIZE,
        .current_len = 0,
        .is_first = true};
    strcpy(json_buf, "[");
    ctx.current_len = 1;

    err = littlefs_loggers_process_logs(log_to_json_array_cb, &ctx);
    strcat(json_buf, "]");

    if (err != ESP_OK && !ctx.overflow)
    {
        ESP_LOGE(TAG, "Failed to build JSON: %d", err);
        free(json_buf);
        return err;
    }

    // 4. Gửi HTTP
    _http_client_init();

    char response_buf[256];
    memset(response_buf, 0, sizeof(response_buf));

    err = _http_client_post(json_buf, response_buf, sizeof(response_buf));

    // --- CHECK KỸ PHẢN HỒI ---
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "HTTP OK. Server response: %s", response_buf);

        // Google App Script trả về: {"result": "success", ...}
        // Ta cần tìm chuỗi "success" để chắc chắn server đã lưu OK.
        // Dùng strstr cho nhanh, không cần parse JSON phức tạp.
        if (strstr(response_buf, "success") != NULL)
        {
            ESP_LOGI(TAG, ">> Data synced CONFIRMED. Clearing local storage.");
            littlefs_loggers_clear();
        }
        else
        {
            ESP_LOGE(TAG, ">> Server reported ERROR! Logs will NOT be deleted.");
            // Đổi err thành FAIL để báo cho hệ thống biết lần sync này không hoàn tất
            err = ESP_FAIL;
        }
    }
    else
    {
        ESP_LOGE(TAG, "Transport failed: %s", esp_err_to_name(err));
    }

    free(json_buf);
    return err;
}
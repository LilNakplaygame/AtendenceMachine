#include "download_manager.h"
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "SDcard.h"

static const char *TAG = "DL_Manager";

#define MAX_RETRY_DOWNLOAD 1
#define RETRY_DELAY_MS 1000

static esp_err_t _download_event_handler(esp_http_client_event_t *evt)
{
    download_context_t *ctx = (download_context_t *)evt->user_data;
    switch (evt->event_id)
    {
    case HTTP_EVENT_ON_DATA:
        if (evt->data_len > 0 && ctx->fp)
        {
            fwrite(evt->data, 1, evt->data_len, ctx->fp);
        }
        break;
    default:
        break;
    }
    return ESP_OK;
}

static esp_err_t _perform_download_core(const char *url, const char *file_path)
{
    if (!url || !file_path)
        return ESP_ERR_INVALID_ARG;

    FILE *f = fopen(file_path, "wb");
    if (!f)
    {
        ESP_LOGE(TAG, "Failed to open file: %s", file_path);
        return ESP_FAIL;
    }

    download_context_t ctx = {.fp = f};

    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 15000,
        .event_handler = _download_event_handler,
        .user_data = &ctx,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        fclose(f);
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Downloading: %s", url);
    esp_err_t err = esp_http_client_perform(client);

    int status_code = esp_http_client_get_status_code(client);
    if (err == ESP_OK && (status_code < 200 || status_code >= 300))
    {
        ESP_LOGE(TAG, "Download error, Status = %d", status_code);
        err = ESP_FAIL;
    }

    esp_http_client_cleanup(client);
    fclose(f);
    return err;
}

esp_err_t dl_manager_secure_download(const char *url, const char *file_path)
{
    esp_err_t err = ESP_FAIL;
    char backup_path[strlen(file_path) + 5];
    snprintf(backup_path, sizeof(backup_path), "%s.bak", file_path);

    bool has_backup = false;

    if (SDcard_file_exists(file_path))
    {
        if (SDcard_file_exists(backup_path))
        {
            unlink(backup_path);
        }
        if (rename(file_path, backup_path) == 0)
        {
            has_backup = true;
        }
    }

    for (int i = 0; i < MAX_RETRY_DOWNLOAD; i++)
    {
        err = _perform_download_core(url, file_path);
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "Download success!");
            break;
        }
        else
        {
            ESP_LOGW(TAG, "Retry %d/%d...", i + 1, MAX_RETRY_DOWNLOAD);
            unlink(file_path);
            vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
        }
    }

    if (err == ESP_OK)
    {
        if (has_backup)
            unlink(backup_path);
    }
    else
    {
        if (has_backup)
            rename(backup_path, file_path);
    }

    return err;
}
#include "http_client_.h"
#include <string.h>
#include <stdbool.h>
#include <ctype.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "cJSON.h"
#include "download_manager.h"
#include "esp_mac.h"

static const char *TAG = "HTTP_Client";

#define NVS_NS_SERVER "server"
#define NVS_KEY_MASTER_URL "master_url"
#define NVS_KEY_SHEET_VIEW_URL "sheet_view"

#define HTTP_TIMEOUT_MS 10000
#define HTTP_REDIRECT_URL_BUF_SIZE 1024
#define HTTP_MAX_CSV_SIZE 16384 // 16KB - for CSV with 300 users (rare operation)
#define HTTP_MAX_JSON_SIZE 4096 // 4KB - for common JSON APIs (frequent operations)

#define MAX_RETRY_DOWNLOAD 1
#define RETRY_DELAY_MS 1000

typedef struct
{
    char *buffer;
    size_t buffer_len;
    size_t data_len;

    char *redirect_url;
    size_t redirect_buf_len;
} http_request_context_t;

static char s_cached_url[HTTP_MAX_URL_LEN] = {0};
static char s_sheet_view_url[HTTP_MAX_URL_LEN] = {0};

static bool s_is_initialized = false;

static esp_err_t _perform_manual_get(const char *url, char *out_buf, size_t out_len, size_t *out_bytes_received);

static esp_err_t _http_event_handler(esp_http_client_event_t *evt)
{
    http_request_context_t *ctx = (http_request_context_t *)evt->user_data;
    int status_code = 0;

    switch (evt->event_id)
    {
    case HTTP_EVENT_ON_HEADER:
        ESP_LOGI(TAG, "Header -> %s: %s", evt->header_key, evt->header_value);
        // Nếu muốn bắt link redirect thủ công (dự phòng)
        if (strcasecmp(evt->header_key, "Location") == 0)
        {
            if (ctx && ctx->redirect_url)
            {
                strncpy(ctx->redirect_url, evt->header_value, ctx->redirect_buf_len - 1);
                ctx->redirect_url[ctx->redirect_buf_len - 1] = '\0';
            }
        }
        break;

    case HTTP_EVENT_ON_DATA:
        // [FIX QUAN TRỌNG TẠI ĐÂY]
        // Lấy mã trạng thái hiện tại (200, 302, 404...)
        status_code = esp_http_client_get_status_code(evt->client);

        // Nếu là Redirect (301, 302, 307), Google thường gửi kèm body HTML rác
        // Ta cần reset data_len về 0 để vứt bỏ đống HTML đó.
        if (status_code == 301 || status_code == 302 || status_code == 307)
        {
            if (ctx)
                ctx->data_len = 0;
            // ESP_LOGD(TAG, "Ignoring Redirect Body (Status %d)", status_code);
            break;
        }

        // Chỉ lưu dữ liệu khi Status là 200 OK
        if (status_code == 200 && evt->data_len > 0)
        {
            if (ctx && ctx->buffer && ctx->buffer_len > 0)
            {
                size_t remain = ctx->buffer_len - ctx->data_len - 1;
                size_t copy_len = (evt->data_len < remain) ? evt->data_len : remain;

                if (copy_len > 0)
                {
                    memcpy(ctx->buffer + ctx->data_len, evt->data, copy_len);
                    ctx->data_len += copy_len;
                    ctx->buffer[ctx->data_len] = '\0';
                }
            }
            else
            {
                ESP_LOGD(TAG, "RX (No Buf): %.*s", evt->data_len, (char *)evt->data);
            }
        }
        break;

    default:
        break;
    }
    return ESP_OK;
}

static void _create_client_config(esp_http_client_config_t *config, const char *url, esp_http_client_method_t method, void *user_data)
{
    memset(config, 0, sizeof(esp_http_client_config_t));
    config->url = url;
    config->method = method;
    config->timeout_ms = HTTP_TIMEOUT_MS;

    // [QUAN TRỌNG NHẤT] Tăng Buffer để chứa Header khổng lồ của Google
    // Link redirect của Google rất dài (>1000 ký tự), nếu buffer nhỏ (512) sẽ bị lỗi
    config->buffer_size = 8192;    // 8KB cho RX (Nhận)
    config->buffer_size_tx = 4096; // 4KB cho TX (Gửi)

    // [QUAN TRỌNG] BẬT Auto Redirect
    if (method == HTTP_METHOD_GET)
    {
        config->disable_auto_redirect = false; // Cho phép thư viện tự nhảy link
        config->max_redirection_count = 5;     // Nhảy tối đa 5 lần
    }
    else
    {
        config->disable_auto_redirect = true; // POST thường ko redirect (hoặc xử lý riêng)
    }

    config->event_handler = _http_event_handler;
    config->user_data = user_data;

    // Giả lập trình duyệt để Google không chặn
    config->user_agent = "Mozilla/5.0 (ESP32)";

    if (strncmp(url, "https", 5) == 0)
    {
        config->transport_type = HTTP_TRANSPORT_OVER_SSL;
        config->crt_bundle_attach = esp_crt_bundle_attach;

        // [QUAN TRỌNG] Bỏ qua check tên miền để tránh lỗi khi Google chuyển từ
        // script.google.com sang doc-xx.googleusercontent.com
        config->skip_cert_common_name_check = false;
    }
}

static esp_err_t _perform_manual_get(const char *url, char *out_buf, size_t out_len, size_t *out_bytes_received)
{
    if (!url)
        return ESP_ERR_INVALID_ARG;

    // Reset buffer trước khi dùng
    if (out_buf && out_len > 0)
        out_buf[0] = '\0';

    // Context để hứng dữ liệu vào buffer
    http_request_context_t ctx = {
        .buffer = out_buf,
        .buffer_len = out_len,
        .data_len = 0,
        .redirect_url = NULL};

    esp_http_client_config_t config;
    _create_client_config(&config, url, HTTP_METHOD_GET, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
        return ESP_FAIL;

    ESP_LOGI(TAG, "GET Requesting (Auto Redirect): %s", url);

    // Thư viện sẽ tự động: Gọi link 1 -> Gặp 302 -> Lấy link 2 -> Gọi link 2 -> Trả về 200
    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK)
    {
        int status = esp_http_client_get_status_code(client);
        int content_len = esp_http_client_get_content_length(client);

        ESP_LOGI(TAG, "Final Status: %d, Content-Len: %d", status, content_len);

        if (status == 200)
        {
            // Trường hợp 1: Dữ liệu đã được event_handler hứng vào buffer
            if (ctx.data_len > 0)
            {
                if (out_bytes_received)
                    *out_bytes_received = ctx.data_len;
                ESP_LOGI(TAG, "Success via Event! Got %d bytes", ctx.data_len);
            }
            // Trường hợp 2: Nếu event chưa chạy (fallback), đọc trực tiếp từ client
            else
            {
                int read_len = esp_http_client_read_response(client, out_buf, out_len);
                if (read_len >= 0)
                {
                    if (out_bytes_received)
                        *out_bytes_received = read_len;
                    out_buf[read_len] = 0; // Null terminate chuỗi
                    ESP_LOGI(TAG, "Success via Read! Got %d bytes", read_len);
                }
            }
        }
        else
        {
            ESP_LOGE(TAG, "Failed with Status: %d. (Web Server returned error HTML)", status);
            err = ESP_FAIL;
        }
    }
    else
    {
        ESP_LOGE(TAG, "Connection Error: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return err;
}

esp_err_t _http_client_init(void)
{
    if (s_is_initialized)
        return ESP_OK;

    // Khởi tạo NVS
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }

    nvs_handle_t nvs_handle;
    err = nvs_open(NVS_NS_SERVER, NVS_READONLY, &nvs_handle);

    if (err == ESP_OK)
    {
        size_t len = sizeof(s_cached_url);
        esp_err_t master_err = nvs_get_str(nvs_handle, NVS_KEY_MASTER_URL, s_cached_url, &len);

        if (master_err == ESP_OK && strlen(s_cached_url) > 0)
        {
            ESP_LOGI(TAG, "Master URL loaded: %s", s_cached_url);
        }
        else
        {
            ESP_LOGW(TAG, "Master URL not configured! Please setup via web interface.");
            s_cached_url[0] = '\0';
        }

        len = sizeof(s_sheet_view_url);
        if (nvs_get_str(nvs_handle, NVS_KEY_SHEET_VIEW_URL, s_sheet_view_url, &len) == ESP_OK)
        {
            ESP_LOGI(TAG, "Sheet View URL loaded: %s", s_sheet_view_url);
        }
        else
        {
            s_sheet_view_url[0] = '\0';
        }

        nvs_close(nvs_handle);
        s_is_initialized = true;
    }
    else
    {
        ESP_LOGE(TAG, "NVS Open Failed");
        s_is_initialized = true;
        s_cached_url[0] = '\0';
        s_sheet_view_url[0] = '\0';
    }

    return ESP_OK;
}

esp_err_t _http_client_get(const char *action, char *response_buf, size_t response_len, size_t *out_bytes_received)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
    {
        ESP_LOGE(TAG, "Client not initialized or URL missing");
        return ESP_ERR_INVALID_STATE;
    }

    if (!action)
    {
        ESP_LOGE(TAG, "Action parameter required");
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t mac[6];
    char device_serial[18];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(device_serial, sizeof(device_serial), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    char full_url[512];
    snprintf(full_url, sizeof(full_url), "%s?serial=%s&action=%s",
             s_cached_url, device_serial, action);

    return _perform_manual_get(full_url, response_buf, response_len, out_bytes_received);
}

esp_err_t _http_client_post(const char *action, const char *post_data, char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
        return ESP_ERR_INVALID_STATE;
    if (!post_data || !action)
        return ESP_ERR_INVALID_ARG;

    uint8_t mac[6];
    char device_serial[18];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(device_serial, sizeof(device_serial), "%02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    char full_url[512];
    snprintf(full_url, sizeof(full_url), "%s?serial=%s&action=%s",
             s_cached_url, device_serial, action);

    if (response_buf && response_len > 0)
    {
        response_buf[0] = '\0';
    }

    char *redirect_url_buf = calloc(1, HTTP_REDIRECT_URL_BUF_SIZE);
    if (!redirect_url_buf)
    {
        ESP_LOGE(TAG, "No memory for redirect buffer");
        return ESP_ERR_NO_MEM;
    }

    http_request_context_t ctx = {
        .buffer = NULL,
        .buffer_len = 0,
        .data_len = 0,
        .redirect_url = redirect_url_buf,
        .redirect_buf_len = HTTP_REDIRECT_URL_BUF_SIZE};

    esp_http_client_config_t config;
    _create_client_config(&config, full_url, HTTP_METHOD_POST, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        free(redirect_url_buf);
        return ESP_FAIL;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));

    ESP_LOGI(TAG, "POST Request --> %s", full_url);
    esp_err_t err = esp_http_client_perform(client);

    int status_code = 0;
    if (err == ESP_OK)
    {
        status_code = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, "POST Status: %d", status_code);
    }
    else
    {
        ESP_LOGE(TAG, "POST Failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);

    if (err == ESP_OK && (status_code == 302 || status_code == 307))
    {
        if (strlen(redirect_url_buf) > 0)
        {
            ESP_LOGW(TAG, "Following Redirect -> %s", redirect_url_buf);
            err = _perform_manual_get(redirect_url_buf, response_buf, response_len, NULL);
        }
        else
        {
            ESP_LOGE(TAG, "Redirect status but no Location header found");
            err = ESP_FAIL;
        }
    }
    else if (status_code == 200)
    {
        ESP_LOGI(TAG, "POST finished with 200 (No redirect followed)");
    }
    else if (status_code == 405)
    {
        ESP_LOGE(TAG, "Error 405: Method Not Allowed (Check Script Deployment settings)");
        err = ESP_FAIL;
    }

    free(redirect_url_buf);
    return err;
}

static esp_err_t http_client_post_and_save_to_sdcard(const char *post_data, const char *file_path)
{
    char *JSON_response = calloc(1, HTTP_MAX_JSON_SIZE);
    if (!JSON_response)
    {
        return ESP_ERR_NO_MEM;
    }
    http_request_context_t ctx = {
        .buffer = JSON_response,
        .buffer_len = HTTP_MAX_JSON_SIZE,
        .redirect_url = NULL,
        .redirect_buf_len = HTTP_REDIRECT_URL_BUF_SIZE};
    esp_http_client_config_t config;
    _create_client_config(&config, "https://api.fpt.ai/hmi/tts/v5", HTTP_METHOD_POST, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "api_key", "7TO66irKB9zBIGAjaH2L34zsjLA4jTyg");
    esp_http_client_set_header(client, "voice", "banmai");
    esp_http_client_set_header(client, "speed", "0");
    esp_http_client_set_header(client, "format", "wav");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));

    esp_err_t err = esp_http_client_perform(client);
    int status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    if (err == ESP_OK && status_code == 200)
    {
        ESP_LOGI(TAG, "Full JSON received: %s", JSON_response);
        cJSON *root = cJSON_Parse(JSON_response);
        if (!root)
        {
            ESP_LOGE(TAG, "JSON parse failed!");
            err = ESP_FAIL;
        }
        else
        {
            cJSON *async_item = cJSON_GetObjectItemCaseSensitive(root, "async");
            if (cJSON_IsString(async_item) && (async_item->valuestring != NULL))
            {
                char *audio_url = async_item->valuestring;
                err = dl_manager_secure_download(audio_url, file_path);
            }
        }
    }
    else
    {
        ESP_LOGE(TAG, "POST failed. Status: %d", status_code);
        err = ESP_FAIL;
    }
    free(JSON_response);
    return err;
}

esp_err_t http_client_secure_download(const char *post_data, const char *file_path)
{
    return http_client_post_and_save_to_sdcard(post_data, file_path);
}

esp_err_t http_client_promt_content(char *post_data, char *JSON_response)
{
    http_request_context_t ctx = {
        .buffer = JSON_response,
        .buffer_len = HTTP_MAX_JSON_SIZE,
        .redirect_url = NULL,
        .redirect_buf_len = 0};
    esp_http_client_config_t config;
    _create_client_config(&config, "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent",
                          HTTP_METHOD_POST, &ctx);
    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "x-goog-api-key", "AIzaSyCH6ODfK7J3mSo2zg3k8Mn8UIPrw_jWoF0");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));

    esp_err_t err = esp_http_client_perform(client);
    int status_code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err == ESP_OK && status_code == 200)
    {
        ESP_LOGI(TAG, "Full JSON received: %s", JSON_response);
    }
    else
    {
        ESP_LOGE(TAG, "post failed, status code: %d", status_code);
    }
    return err;
}

esp_err_t http_client_get_master_url(char *buf, size_t len)
{
    if (!buf || len == 0)
        return ESP_ERR_INVALID_ARG;

    if (s_is_initialized && strlen(s_cached_url) > 0)
    {
        strncpy(buf, s_cached_url, len - 1);
        buf[len - 1] = '\0';
        return ESP_OK;
    }
    else
    {
        buf[0] = '\0';
        return ESP_ERR_NOT_FOUND;
    }
}

esp_err_t http_client_get_sheet_view_url(char *buf, size_t len)
{
    if (!buf || len == 0)
        return ESP_ERR_INVALID_ARG;

    if (s_is_initialized && strlen(s_sheet_view_url) > 0)
    {
        strncpy(buf, s_sheet_view_url, len - 1);
        buf[len - 1] = '\0';
        return ESP_OK;
    }
    else
    {
        buf[0] = '\0';
        return ESP_ERR_NOT_FOUND;
    }
}

esp_err_t http_client_set_master_url(const char *url)
{
    if (!url || strncmp(url, "https://", 8) != 0)
        return ESP_ERR_INVALID_ARG;

    if (strlen(url) >= HTTP_MAX_URL_LEN)
        return ESP_ERR_INVALID_SIZE;

    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle);
    if (err != ESP_OK)
        return err;

    err = nvs_set_str(nvs_handle, NVS_KEY_MASTER_URL, url);
    if (err == ESP_OK)
        err = nvs_commit(nvs_handle);

    nvs_close(nvs_handle);

    if (err == ESP_OK)
    {
        strncpy(s_cached_url, url, HTTP_MAX_URL_LEN - 1);
        s_cached_url[HTTP_MAX_URL_LEN - 1] = '\0';

        s_is_initialized = true;
        ESP_LOGI(TAG, "Master URL updated: %s", s_cached_url);
    }

    return err;
}

esp_err_t http_client_generate_url_from_email(const char *email, char *out_url, size_t out_len)
{
    if (!email || !out_url)
        return ESP_ERR_INVALID_ARG;
    memset(out_url, 0, out_len);

    if (strlen(s_cached_url) == 0)
    {
        ESP_LOGE(TAG, "Master URL not configured! Cannot generate sheet.");
        return ESP_ERR_INVALID_STATE;
    }

    char post_data[256];
    snprintf(post_data, sizeof(post_data),
             "{\"user_email\":\"%s\"}",
             email);

    char *json_resp = calloc(1, HTTP_MAX_JSON_SIZE);
    if (!json_resp)
        return ESP_ERR_NO_MEM;

    ESP_LOGI(TAG, "Requesting new sheet for %s...", email);
    esp_err_t err = _http_client_post("setup", post_data, json_resp, HTTP_MAX_JSON_SIZE);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP Request failed: %s", esp_err_to_name(err));
        free(json_resp);
        return err;
    }

    ESP_LOGI(TAG, "Master Server Response: %s", json_resp);
    cJSON *root = cJSON_Parse(json_resp);

    if (!root)
    {
        ESP_LOGE(TAG, "JSON Parse Error");
        free(json_resp);
        return ESP_FAIL;
    }

    cJSON *result_item = cJSON_GetObjectItem(root, "result");
    if (cJSON_IsString(result_item) && strcmp(result_item->valuestring, "error") == 0)
    {
        cJSON *msg_item = cJSON_GetObjectItem(root, "message");
        if (msg_item && msg_item->valuestring)
        {
            ESP_LOGE(TAG, "GAS Server Error: %s", msg_item->valuestring);
        }
        else
        {
            ESP_LOGE(TAG, "Server returned error status");
        }
        cJSON_Delete(root);
        free(json_resp);
        return ESP_FAIL;
    }

    cJSON *sheet_url_item = cJSON_GetObjectItem(root, "sheet_url");

    if (!cJSON_IsString(sheet_url_item) || !sheet_url_item->valuestring)
    {
        ESP_LOGE(TAG, "Missing 'sheet_url' field in response");
        cJSON_Delete(root);
        free(json_resp);
        return ESP_FAIL;
    }

    strncpy(out_url, sheet_url_item->valuestring, out_len - 1);
    out_url[out_len - 1] = '\0';

    ESP_LOGI(TAG, "Received Sheet URL: %s", out_url);

    ESP_LOGI(TAG, "Saving Sheet View URL to NVS...");

    nvs_handle_t nvs_handle;
    esp_err_t nvs_err = nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle);
    if (nvs_err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to open NVS: %s", esp_err_to_name(nvs_err));
        cJSON_Delete(root);
        free(json_resp);
        return nvs_err;
    }

    nvs_err = nvs_set_str(nvs_handle, NVS_KEY_SHEET_VIEW_URL, out_url);
    if (nvs_err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to save Sheet URL: %s", esp_err_to_name(nvs_err));
        nvs_close(nvs_handle);
        cJSON_Delete(root);
        free(json_resp);
        return nvs_err;
    }

    nvs_err = nvs_commit(nvs_handle);
    nvs_close(nvs_handle);

    if (nvs_err == ESP_OK)
    {
        strncpy(s_sheet_view_url, out_url, HTTP_MAX_URL_LEN - 1);
        s_sheet_view_url[HTTP_MAX_URL_LEN - 1] = '\0';

        ESP_LOGI(TAG, "Device setup complete!");
        ESP_LOGI(TAG, "Email: %s", email);
        ESP_LOGI(TAG, "Sheet URL: %s", out_url);
    }

    cJSON_Delete(root);
    free(json_resp);
    return nvs_err;
}

bool http_client_post_single_log(char *json_payload)
{
    if (json_payload == NULL)
        return false;

    if (strlen(s_cached_url) == 0 || !s_is_initialized)
    {
        ESP_LOGE(TAG, "Master URL not configured! Cannot post log.");
        return false;
    }

    char rx_buf[512];
    memset(rx_buf, 0, sizeof(rx_buf));

    esp_err_t err = _http_client_post("log", json_payload, rx_buf, sizeof(rx_buf));

    if (err == ESP_OK)
    {
        if (strstr(rx_buf, "success") != NULL || strstr(rx_buf, "Success") != NULL)
        {
            ESP_LOGI(TAG, "Log sent OK.");
            return true;
        }
        else
        {
            ESP_LOGE(TAG, "Server refused: %s", rx_buf);
            return false;
        }
    }
    else
    {
        ESP_LOGE(TAG, "Network failed: %s", esp_err_to_name(err));
        return false;
    }
}

bool http_client_post_logs_batch(const char *csv_data, size_t csv_len)
{
    if (csv_data == NULL || csv_len == 0)
        return false;

    if (strlen(s_cached_url) == 0 || !s_is_initialized)
    {
        ESP_LOGE(TAG, "Master URL not configured!");
        return false;
    }
    cJSON *root = cJSON_CreateObject();
    if (root == NULL)
    {
        ESP_LOGE(TAG, "Failed to create JSON");
        return false;
    }

    cJSON_AddStringToObject(root, "csv_data", csv_data);

    char *json_payload = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (json_payload == NULL)
    {
        ESP_LOGE(TAG, "Failed to serialize JSON");
        return false;
    }

    char rx_buf[512];
    memset(rx_buf, 0, sizeof(rx_buf));

    ESP_LOGI(TAG, "Uploading batch (%d bytes CSV)...", csv_len);
    esp_err_t err = _http_client_post("upload_logs", json_payload, rx_buf, sizeof(rx_buf));

    cJSON_free(json_payload);

    if (err == ESP_OK)
    {
        if (strstr(rx_buf, "success") != NULL)
        {
            ESP_LOGI(TAG, "Batch upload OK: %s", rx_buf);
            return true;
        }
        else
        {
            ESP_LOGE(TAG, "Server rejected: %s", rx_buf);
            return false;
        }
    }
    else
    {
        ESP_LOGE(TAG, "Network error: %s", esp_err_to_name(err));
        return false;
    }
}

esp_err_t http_client_check_version(char *out_version, size_t out_len)
{
    if (strlen(s_cached_url) == 0 || !s_is_initialized)
    {
        ESP_LOGE(TAG, "Master URL not configured");
        return ESP_ERR_INVALID_STATE;
    }

    char rx_buf[512]; // Tăng buffer lên để chứa chuỗi JSON
    memset(rx_buf, 0, sizeof(rx_buf));

    ESP_LOGI(TAG, "Checking server version (JSON)...");

    // Gửi lệnh
    esp_err_t err = _http_client_get("check_version", rx_buf, sizeof(rx_buf), NULL);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Network error: %s", esp_err_to_name(err));
        return err;
    }

    // --- LOGIC ĐỌC JSON ---
    cJSON *root = cJSON_Parse(rx_buf);
    if (root == NULL)
    {
        ESP_LOGE(TAG, "Failed to parse JSON version. Response: %s", rx_buf);
        return ESP_FAIL;
    }

    cJSON *ver_item = cJSON_GetObjectItem(root, "version");
    if (cJSON_IsString(ver_item) && (ver_item->valuestring != NULL))
    {
        strncpy(out_version, ver_item->valuestring, out_len - 1);
        out_version[out_len - 1] = '\0';
        ESP_LOGI(TAG, "Server version: %s", out_version);
        cJSON_Delete(root);
        return ESP_OK;
    }

    ESP_LOGE(TAG, "JSON missing 'version' key");
    cJSON_Delete(root);
    return ESP_FAIL;
}

esp_err_t http_client_fetch_csv(char **out_csv, size_t *out_len)
{
    if (strlen(s_cached_url) == 0 || !s_is_initialized)
    {
        ESP_LOGE(TAG, "Master URL not configured");
        return ESP_ERR_INVALID_STATE;
    }

    char *csv_buf = malloc(HTTP_MAX_CSV_SIZE);
    if (!csv_buf)
    {
        ESP_LOGE(TAG, "Failed to allocate CSV buffer");
        return ESP_ERR_NO_MEM;
    }

    size_t bytes_received = 0;
    ESP_LOGI(TAG, "Fetching members (CSV format)...");
    esp_err_t err = _http_client_get("get_users", csv_buf, HTTP_MAX_CSV_SIZE, &bytes_received);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "CSV fetch failed: %s", esp_err_to_name(err));
        free(csv_buf);
        return err;
    }

    if (bytes_received == 0)
    {
        ESP_LOGI(TAG, "No members found");
        free(csv_buf);
        *out_csv = NULL;
        *out_len = 0;
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Received %d bytes of CSV data", bytes_received);
    *out_csv = csv_buf;
    *out_len = bytes_received;
    return ESP_OK;
}

esp_err_t http_client_fetch_csv_with_version(const char *current_version, char **out_csv, size_t *out_len)
{
    // 1. Kiểm tra khởi tạo (giống hàm fetch cũ)
    if (strlen(s_cached_url) == 0 || !s_is_initialized)
    {
        ESP_LOGE(TAG, "Master URL not configured");
        return ESP_ERR_INVALID_STATE;
    }

    // 2. Cấp phát bộ nhớ cho CSV
    char *csv_buf = malloc(HTTP_MAX_CSV_SIZE);
    if (!csv_buf)
    {
        ESP_LOGE(TAG, "Failed to allocate CSV buffer");
        return ESP_ERR_NO_MEM;
    }

    // 3. TẠO CHUỖI ACTION "KÉP"
    // Mẹo: Ghép luôn tham số ver vào chuỗi action
    // Kết quả URL sẽ là: ...?serial=XXX&action=get_users&ver=current_version
    char action_param[128];
    snprintf(action_param, sizeof(action_param), "get_users&ver=%s", current_version);

    // 4. GỌI HÀM CÓ SẴN
    ESP_LOGI(TAG, "Smart Sync calling: %s", action_param);

    size_t bytes_received = 0;
    esp_err_t err = _http_client_get(action_param, csv_buf, HTTP_MAX_CSV_SIZE, &bytes_received);

    // 5. Xử lý kết quả
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "CSV fetch failed: %s", esp_err_to_name(err));
        free(csv_buf);
        return err;
    }

    if (bytes_received == 0)
    {
        ESP_LOGW(TAG, "Received empty response from server");
        free(csv_buf);
        *out_csv = NULL;
        *out_len = 0;
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Received %d bytes via Smart Sync", (int)bytes_received);
    *out_csv = csv_buf;
    *out_len = bytes_received;

    return ESP_OK;
}
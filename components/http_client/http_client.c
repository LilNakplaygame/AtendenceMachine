#include "http_client.h"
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

static const char *TAG = "Firebase_Client";

// --- NVS KEYS ĐÃ ĐƯỢC CẬP NHẬT ---
#define NVS_NS_SERVER "server"
#define NVS_KEY_FIREBASE_URL "fb_url" // Đổi từ gas_url sang fb_url

#define HTTP_TIMEOUT_MS 15000
#define HTTP_MAX_URL_LEN 256
#define HTTP_MAX_JSON_SIZE 2048

/* --- INTERNAL DATA STRUCTURES --- */
typedef struct
{
    char *buffer;      // Buffer người dùng truyền vào để nhận phản hồi
    size_t buffer_len; // Kích thước tối đa của buffer
    size_t data_len;   // Độ dài dữ liệu thực tế đã ghi vào buffer
} http_request_context_t;

static char s_cached_url[HTTP_MAX_URL_LEN] = {0};
static bool s_is_initialized = false;
static char s_device_serial[18] = {0};

/* --- HELPER: LẤY ĐỊA CHỈ MAC LÀM ID THIẾT BỊ --- */
static const char *get_device_serial(void)
{
    if (s_device_serial[0] == '\0')
    {
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        snprintf(s_device_serial, sizeof(s_device_serial), "%02X:%02X:%02X:%02X:%02X:%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    return s_device_serial;
}

/* ======================================================================
   SỬA HÀM NÀY: KHÔNG CỘNG THÊM .json NỮA ĐỂ XÀI ĐƯỢC QUERY (?orderBy...)
   ====================================================================== */
static void format_firebase_url(char *out_url, size_t max_len, const char *path)
{
    char base_url[HTTP_MAX_URL_LEN];
    strncpy(base_url, s_cached_url, sizeof(base_url));
    int len = strlen(base_url);
    if (len > 0 && base_url[len - 1] == '/')
    {
        base_url[len - 1] = '\0';
    }

    const char *p = path;
    if (p[0] == '/')
    {
        p++;
    }

    // Nối nguyên xi đường dẫn, không tự chèn chữ .json vào đuôi nữa
    snprintf(out_url, max_len, "%s/%s", base_url, p);
}

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    http_request_context_t *ctx = (http_request_context_t *)evt->user_data;
    switch (evt->event_id)
    {
    case HTTP_EVENT_ON_DATA:
        if (evt->data_len > 0 && ctx && ctx->buffer && ctx->buffer_len > 0)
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
        break;
    default:
        break;
    }
    return ESP_OK;
}

/* --- CONFIG HELPER --- */
static void create_client_config(esp_http_client_config_t *config, const char *url, esp_http_client_method_t method, void *user_data)
{
    memset(config, 0, sizeof(esp_http_client_config_t));
    config->url = url;
    config->method = method;
    config->timeout_ms = HTTP_TIMEOUT_MS;
    config->disable_auto_redirect = true;
    config->event_handler = http_event_handler;
    config->user_data = user_data;

    if (strncmp(url, "https", 5) == 0)
    {
        config->transport_type = HTTP_TRANSPORT_OVER_SSL;
        config->crt_bundle_attach = esp_crt_bundle_attach;
        config->skip_cert_common_name_check = true;
    }
}

/* ==========================================================================
   CÁC HÀM KHỞI TẠO VÀ CẬP NHẬT URL
   ========================================================================== */

esp_err_t http_client_init(void)
{
    if (s_is_initialized)
        return ESP_OK;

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
        err = nvs_get_str(nvs_handle, NVS_KEY_FIREBASE_URL, s_cached_url, &len);
        nvs_close(nvs_handle);

        if (err == ESP_OK)
        {
            s_is_initialized = true;
            ESP_LOGI(TAG, "Init OK. Firebase URL: %s", s_cached_url);
        }
        else
        {
            ESP_LOGW(TAG, "Firebase URL not found in NVS");
            s_cached_url[0] = '\0';
            s_is_initialized = true;
        }
    }
    else
    {
        s_is_initialized = true;
    }
    return ESP_OK;
}

esp_err_t http_client_update_url(const char *new_url)
{
    if (!new_url || strlen(new_url) >= HTTP_MAX_URL_LEN)
        return ESP_ERR_INVALID_ARG;

    nvs_handle_t nvs_handle;
    if (nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle) != ESP_OK)
        return ESP_FAIL;

    esp_err_t err = nvs_set_str(nvs_handle, NVS_KEY_FIREBASE_URL, new_url);
    if (err == ESP_OK)
        err = nvs_commit(nvs_handle);
    nvs_close(nvs_handle);

    if (err == ESP_OK)
    {
        strncpy(s_cached_url, new_url, HTTP_MAX_URL_LEN - 1);
        s_is_initialized = true;
        ESP_LOGI(TAG, "Firebase URL Updated: %s", s_cached_url);
    }
    return err;
}

/* ==========================================================================
   CÁC HÀM GET / POST / PUT LÊN FIREBASE ĐÃ CHUẨN HÓA
   ========================================================================== */

esp_err_t firebase_client_get(const char *path, char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
        return ESP_ERR_INVALID_STATE;
    if (response_buf)
        response_buf[0] = '\0';

    char full_url[512];
    format_firebase_url(full_url, sizeof(full_url), path);

    http_request_context_t ctx = {.buffer = response_buf, .buffer_len = response_len, .data_len = 0};
    esp_http_client_config_t config;
    create_client_config(&config, full_url, HTTP_METHOD_GET, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
        return ESP_FAIL;

    ESP_LOGI(TAG, "Firebase GET --> %s", full_url);
    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK)
    {
        int status_code = esp_http_client_get_status_code(client);
        if (status_code != 200)
            err = ESP_FAIL;
    }
    esp_http_client_cleanup(client);
    return err;
}

esp_err_t firebase_client_post(const char *path, const char *json_data, char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
        return ESP_ERR_INVALID_STATE;
    if (response_buf)
        response_buf[0] = '\0';

    char full_url[512];
    format_firebase_url(full_url, sizeof(full_url), path);

    http_request_context_t ctx = {.buffer = response_buf, .buffer_len = response_len, .data_len = 0};
    esp_http_client_config_t config;
    create_client_config(&config, full_url, HTTP_METHOD_POST, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, json_data, strlen(json_data));

    ESP_LOGI(TAG, "Firebase POST --> %s", full_url);
    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK)
    {
        int status = esp_http_client_get_status_code(client);
        if (status != 200)
            err = ESP_FAIL;
    }
    esp_http_client_cleanup(client);
    return err;
}

esp_err_t firebase_client_put(const char *path, const char *json_data, char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
        return ESP_ERR_INVALID_STATE;
    if (response_buf)
        response_buf[0] = '\0';

    char full_url[512];
    format_firebase_url(full_url, sizeof(full_url), path);

    http_request_context_t ctx = {.buffer = response_buf, .buffer_len = response_len, .data_len = 0};
    esp_http_client_config_t config;
    create_client_config(&config, full_url, HTTP_METHOD_PUT, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, json_data, strlen(json_data));

    ESP_LOGI(TAG, "Firebase PUT --> %s", full_url);
    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK)
    {
        if (esp_http_client_get_status_code(client) != 200)
            err = ESP_FAIL;
    }
    esp_http_client_cleanup(client);
    return err;
}

// static esp_err_t http_client_post_and_save_to_sdcard(const char *post_data, const char *file_path)
// {
//     // ... [GIỮ NGUYÊN CODE CŨ CỦA BẠN] ...
//     char *JSON_response = calloc(1, HTTP_MAX_JSON_SIZE);
//     if (!JSON_response) return ESP_ERR_NO_MEM;

//     http_request_context_t ctx = { .buffer = JSON_response, .buffer_len = HTTP_MAX_JSON_SIZE };
//     esp_http_client_config_t config;
//     create_client_config(&config, "https://api.fpt.ai/hmi/tts/v5", HTTP_METHOD_POST, &ctx);

//     esp_http_client_handle_t client = esp_http_client_init(&config);
//     esp_http_client_set_header(client, "Content-Type", "application/json");
//     esp_http_client_set_header(client, "api_key", "mTFyfbQL3071Mwng14r7AyrNf033UVfN");
//     esp_http_client_set_header(client, "voice", "banmai");
//     esp_http_client_set_header(client, "speed", "0");
//     esp_http_client_set_header(client, "format", "wav");
//     esp_http_client_set_post_field(client, post_data, strlen(post_data));

//     esp_err_t err = esp_http_client_perform(client);
//     int status_code = esp_http_client_get_status_code(client);
//     esp_http_client_cleanup(client);

//     if (err == ESP_OK && status_code == 200) {
//         cJSON *root = cJSON_Parse(JSON_response);
//         if (root) {
//             cJSON *async_item = cJSON_GetObjectItemCaseSensitive(root, "async");
//             if (cJSON_IsString(async_item) && (async_item->valuestring != NULL)) {
//                 err = dl_manager_secure_download(async_item->valuestring, file_path);
//             }
//             cJSON_Delete(root);
//         } else err = ESP_FAIL;
//     } else err = ESP_FAIL;

//     free(JSON_response);
//     return err;
// }

// esp_err_t http_client_secure_download(const char *post_data, const char *file_path)
// {
//     return http_client_post_and_save_to_sdcard(post_data, file_path);
// }

// esp_err_t http_client_promt_content(char *post_data, char *JSON_response)
// {
//     // ... [GIỮ NGUYÊN CODE CŨ CỦA BẠN] ...
//     http_request_context_t ctx = { .buffer = JSON_response, .buffer_len = HTTP_MAX_JSON_SIZE };
//     esp_http_client_config_t config;
//     create_client_config(&config, "https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent", HTTP_METHOD_POST, &ctx);

//     esp_http_client_handle_t client = esp_http_client_init(&config);
//     esp_http_client_set_header(client, "Content-Type", "application/json");
//     esp_http_client_set_header(client, "x-goog-api-key", "AIzaSyBRr__ItUSPhwHpCYJvtkIdRiAZfdVT5-M");
//     esp_http_client_set_post_field(client, post_data, strlen(post_data));

//     esp_err_t err = esp_http_client_perform(client);
//     int status_code = esp_http_client_get_status_code(client);
//     esp_http_client_cleanup(client);

//     if (err == ESP_OK && status_code == 200) {
//         ESP_LOGI(TAG, "Gemini OK");
//     } else {
//         ESP_LOGE(TAG, "Gemini failed, status: %d", status_code);
//     }
//     return err;
// }
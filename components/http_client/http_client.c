// #include "http_client.h"
// #include <string.h>
// #include <stdbool.h>
// #include <ctype.h>
// #include "esp_log.h"
// #include "esp_http_client.h"
// #include "esp_crt_bundle.h"
// #include "nvs_flash.h"
// #include "nvs.h"
// #include "cJSON.h"
// #include "download_manager.h"
// #include "esp_mac.h"

// static const char *TAG = "Firebase_Client";

// // --- NVS KEYS ĐÃ ĐƯỢC CẬP NHẬT ---
// #define NVS_NS_SERVER "server"
// #define NVS_KEY_FIREBASE_URL "fb_url" // Đổi từ gas_url sang fb_url

// #define HTTP_TIMEOUT_MS 15000
// #define HTTP_MAX_URL_LEN 256
// #define HTTP_MAX_JSON_SIZE 2048

// /* --- INTERNAL DATA STRUCTURES --- */
// typedef struct
// {
//     char *buffer;      // Buffer người dùng truyền vào để nhận phản hồi
//     size_t buffer_len; // Kích thước tối đa của buffer
//     size_t data_len;   // Độ dài dữ liệu thực tế đã ghi vào buffer
// } http_request_context_t;

// static char s_cached_url[HTTP_MAX_URL_LEN] = {0};
// static bool s_is_initialized = false;
// static char s_device_serial[18] = {0};

// /* --- HELPER: LẤY ĐỊA CHỈ MAC LÀM ID THIẾT BỊ --- */
// static const char *get_device_serial(void)
// {
//     if (s_device_serial[0] == '\0')
//     {
//         uint8_t mac[6];
//         esp_read_mac(mac, ESP_MAC_WIFI_STA);
//         snprintf(s_device_serial, sizeof(s_device_serial), "%02X:%02X:%02X:%02X:%02X:%02X",
//                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
//     }
//     return s_device_serial;
// }

// /* ======================================================================
//    SỬA HÀM NÀY: KHÔNG CỘNG THÊM .json NỮA ĐỂ XÀI ĐƯỢC QUERY (?orderBy...)
//    ====================================================================== */
// static void format_firebase_url(char *out_url, size_t max_len, const char *path)
// {
//     char base_url[HTTP_MAX_URL_LEN];
//     strncpy(base_url, s_cached_url, sizeof(base_url));
//     int len = strlen(base_url);
//     if (len > 0 && base_url[len - 1] == '/')
//     {
//         base_url[len - 1] = '\0';
//     }

//     const char *p = path;
//     if (p[0] == '/')
//     {
//         p++;
//     }

//     // Nối nguyên xi đường dẫn, không tự chèn chữ .json vào đuôi nữa
//     snprintf(out_url, max_len, "%s/%s", base_url, p);
// }

// static esp_err_t http_event_handler(esp_http_client_event_t *evt)
// {
//     http_request_context_t *ctx = (http_request_context_t *)evt->user_data;
//     switch (evt->event_id)
//     {
//     case HTTP_EVENT_ON_DATA:
//         if (evt->data_len > 0 && ctx && ctx->buffer && ctx->buffer_len > 0)
//         {
//             size_t remain = ctx->buffer_len - ctx->data_len - 1;
//             size_t copy_len = (evt->data_len < remain) ? evt->data_len : remain;

//             if (copy_len > 0)
//             {
//                 memcpy(ctx->buffer + ctx->data_len, evt->data, copy_len);
//                 ctx->data_len += copy_len;
//                 ctx->buffer[ctx->data_len] = '\0';
//             }
//         }
//         break;
//     default:
//         break;
//     }
//     return ESP_OK;
// }

// /* --- CONFIG HELPER --- */
// static void create_client_config(esp_http_client_config_t *config, const char *url, esp_http_client_method_t method, void *user_data)
// {
//     memset(config, 0, sizeof(esp_http_client_config_t));
//     config->url = url;
//     config->method = method;
//     config->timeout_ms = HTTP_TIMEOUT_MS;
//     config->disable_auto_redirect = true;
//     config->event_handler = http_event_handler;
//     config->user_data = user_data;

//     if (strncmp(url, "https", 5) == 0)
//     {
//         config->transport_type = HTTP_TRANSPORT_OVER_SSL;
//         config->crt_bundle_attach = esp_crt_bundle_attach;
//         config->skip_cert_common_name_check = true;
//     }
// }

// /* ==========================================================================
//    CÁC HÀM KHỞI TẠO VÀ CẬP NHẬT URL
//    ========================================================================== */

// esp_err_t http_client_init(void)
// {
//     if (s_is_initialized)
//         return ESP_OK;

//     esp_err_t err = nvs_flash_init();
//     if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND)
//     {
//         ESP_ERROR_CHECK(nvs_flash_erase());
//         err = nvs_flash_init();
//     }

//     nvs_handle_t nvs_handle;
//     err = nvs_open(NVS_NS_SERVER, NVS_READONLY, &nvs_handle);

//     if (err == ESP_OK)
//     {
//         size_t len = sizeof(s_cached_url);
//         err = nvs_get_str(nvs_handle, NVS_KEY_FIREBASE_URL, s_cached_url, &len);
//         nvs_close(nvs_handle);

//         if (err == ESP_OK)
//         {
//             s_is_initialized = true;
//             ESP_LOGI(TAG, "Init OK. Firebase URL: %s", s_cached_url);
//         }
//         else
//         {
//             ESP_LOGW(TAG, "Firebase URL not found in NVS");
//             s_cached_url[0] = '\0';
//             s_is_initialized = true;
//         }
//     }
//     else
//     {
//         s_is_initialized = true;
//     }
//     return ESP_OK;
// }

// esp_err_t http_client_update_url(const char *new_url)
// {
//     if (!new_url || strlen(new_url) >= HTTP_MAX_URL_LEN)
//         return ESP_ERR_INVALID_ARG;

//     nvs_handle_t nvs_handle;
//     if (nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle) != ESP_OK)
//         return ESP_FAIL;

//     esp_err_t err = nvs_set_str(nvs_handle, NVS_KEY_FIREBASE_URL, new_url);
//     if (err == ESP_OK)
//         err = nvs_commit(nvs_handle);
//     nvs_close(nvs_handle);

//     if (err == ESP_OK)
//     {
//         strncpy(s_cached_url, new_url, HTTP_MAX_URL_LEN - 1);
//         s_is_initialized = true;
//         ESP_LOGI(TAG, "Firebase URL Updated: %s", s_cached_url);
//     }
//     return err;
// }

// esp_err_t firebase_client_get(const char *path, char *response_buf, size_t response_len)
// {
//     if (!s_is_initialized || s_cached_url[0] == '\0')
//         return ESP_ERR_INVALID_STATE;
//     if (response_buf)
//         response_buf[0] = '\0';

//     char full_url[512];
//     format_firebase_url(full_url, sizeof(full_url), path);

//     http_request_context_t ctx = {.buffer = response_buf, .buffer_len = response_len, .data_len = 0};
//     esp_http_client_config_t config;
//     create_client_config(&config, full_url, HTTP_METHOD_GET, &ctx);

//     esp_http_client_handle_t client = esp_http_client_init(&config);
//     if (!client)
//         return ESP_FAIL;

//     ESP_LOGI(TAG, "Firebase GET --> %s", full_url);
//     esp_err_t err = esp_http_client_perform(client);

//     if (err == ESP_OK)
//     {
//         int status_code = esp_http_client_get_status_code(client);
//         if (status_code != 200)
//             err = ESP_FAIL;
//     }
//     esp_http_client_cleanup(client);
//     return err;
// }

// esp_err_t firebase_client_post(const char *path, const char *json_data, char *response_buf, size_t response_len)
// {
//     if (!s_is_initialized || s_cached_url[0] == '\0')
//         return ESP_ERR_INVALID_STATE;
//     if (response_buf)
//         response_buf[0] = '\0';

//     char full_url[512];
//     format_firebase_url(full_url, sizeof(full_url), path);

//     http_request_context_t ctx = {.buffer = response_buf, .buffer_len = response_len, .data_len = 0};
//     esp_http_client_config_t config;
//     create_client_config(&config, full_url, HTTP_METHOD_POST, &ctx);

//     esp_http_client_handle_t client = esp_http_client_init(&config);
//     esp_http_client_set_header(client, "Content-Type", "application/json");
//     esp_http_client_set_post_field(client, json_data, strlen(json_data));

//     ESP_LOGI(TAG, "Firebase POST --> %s", full_url);
//     esp_err_t err = esp_http_client_perform(client);

//     if (err == ESP_OK)
//     {
//         int status = esp_http_client_get_status_code(client);
//         if (status != 200)
//             err = ESP_FAIL;
//     }
//     esp_http_client_cleanup(client);
//     return err;
// }

// esp_err_t firebase_client_put(const char *path, const char *json_data, char *response_buf, size_t response_len)
// {
//     if (!s_is_initialized || s_cached_url[0] == '\0')
//         return ESP_ERR_INVALID_STATE;
//     if (response_buf)
//         response_buf[0] = '\0';

//     char full_url[512];
//     format_firebase_url(full_url, sizeof(full_url), path);

//     http_request_context_t ctx = {.buffer = response_buf, .buffer_len = response_len, .data_len = 0};
//     esp_http_client_config_t config;
//     create_client_config(&config, full_url, HTTP_METHOD_PUT, &ctx);

//     esp_http_client_handle_t client = esp_http_client_init(&config);
//     esp_http_client_set_header(client, "Content-Type", "application/json");
//     esp_http_client_set_post_field(client, json_data, strlen(json_data));

//     ESP_LOGI(TAG, "Firebase PUT --> %s", full_url);
//     esp_err_t err = esp_http_client_perform(client);

//     if (err == ESP_OK)
//     {
//         if (esp_http_client_get_status_code(client) != 200)
//             err = ESP_FAIL;
//     }
//     esp_http_client_cleanup(client);
//     return err;
// }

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
#include "esp_mac.h" // THÊM: Thư viện lấy địa chỉ MAC

static const char *TAG = "HTTP_Client";

#define NVS_NS_SERVER "server"
#define NVS_KEY_GAS_URL "gas_url"
#define NVS_SPEECH_URL "speech_url"
#define NVS_SPEECH_APIKEY "speech_apikey"
#define NVS_KEY_SHEET_URL "sheet_url"

#define HTTP_TIMEOUT_MS 15000
#define HTTP_MAX_URL_LEN 256
#define HTTP_REDIRECT_URL_BUF_SIZE 1024
#define HTTP_MAX_JSON_SIZE 2048

#define MAX_RETRY_DOWNLOAD 1
#define RETRY_DELAY_MS 1000

/* --- INTERNAL DATA STRUCTURES --- */
typedef struct
{
    char *buffer;      // Buffer người dùng truyền vào để nhận phản hồi
    size_t buffer_len; // Kích thước tối đa của buffer
    size_t data_len;   // Độ dài dữ liệu thực tế đã ghi vào buffer

    char *redirect_url; // Buffer nội bộ để hứng URL chuyển hướng (Location header)
    size_t redirect_buf_len;
} http_request_context_t;

static char s_cached_url[HTTP_MAX_URL_LEN] = {0};
static bool s_is_initialized = false;

// THÊM: Biến lưu trữ MAC address để không phải đọc lại nhiều lần
static char s_device_serial[18] = {0};

// THÊM: Hàm Helper lấy địa chỉ MAC
static const char *_get_device_serial(void)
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

static esp_err_t _perform_manual_get(const char *url, char *out_buf, size_t out_len);

static esp_err_t _http_event_handler(esp_http_client_event_t *evt)
{
    http_request_context_t *ctx = (http_request_context_t *)evt->user_data;

    switch (evt->event_id)
    {
    case HTTP_EVENT_ON_HEADER:
        ESP_LOGI(TAG, "Header -> %s: %s", evt->header_key, evt->header_value);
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
        if (evt->data_len > 0)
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

/* --- CONFIG HELPER --- */
static void _create_client_config(esp_http_client_config_t *config, const char *url, esp_http_client_method_t method, void *user_data)
{
    memset(config, 0, sizeof(esp_http_client_config_t));
    config->url = url;
    config->method = method;
    config->timeout_ms = HTTP_TIMEOUT_MS;

    if (method == HTTP_METHOD_GET)
    {
        config->disable_auto_redirect = false;
    }
    else
    {
        config->disable_auto_redirect = true;
    }

    config->event_handler = _http_event_handler;
    config->user_data = user_data;

    if (strncmp(url, "https", 5) == 0)
    {
        config->transport_type = HTTP_TRANSPORT_OVER_SSL;
        config->crt_bundle_attach = esp_crt_bundle_attach;
        config->skip_cert_common_name_check = false;
    }
}

/* --- PRIVATE: PERFORM MANUAL GET --- */
static esp_err_t _perform_manual_get(const char *url, char *out_buf, size_t out_len)
{
    if (!url)
        return ESP_ERR_INVALID_ARG;

    if (out_buf && out_len > 0)
    {
        out_buf[0] = '\0';
    }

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

    ESP_LOGI(TAG, "Manual GET Requesting: %s", url);
    esp_err_t err = esp_http_client_perform(client);

    if (err == ESP_OK)
    {
        int status = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, "GET Status: %d", status);
        if (status >= 200 && status < 300)
        {
            // Success
        }
        else
        {
            ESP_LOGW(TAG, "GET returned non-200 status");
            err = ESP_FAIL;
        }
    }
    else
    {
        ESP_LOGE(TAG, "GET Failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return err;
}

esp_err_t _http_client_init(void)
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
        err = nvs_get_str(nvs_handle, NVS_KEY_GAS_URL, s_cached_url, &len);
        nvs_close(nvs_handle);

        if (err == ESP_OK)
        {
            s_is_initialized = true;
            ESP_LOGI(TAG, "Init OK. Loaded URL: %s", s_cached_url);
        }
        else
        {
            ESP_LOGW(TAG, "URL not found in NVS");
            s_cached_url[0] = '\0';
            s_is_initialized = true;
        }
    }
    else
    {
        ESP_LOGE(TAG, "NVS Open Failed");
        s_is_initialized = true;
        s_cached_url[0] = '\0';
    }
    return ESP_OK;
}

esp_err_t _http_client_update_url(const char *new_url)
{
    if (!new_url || strlen(new_url) >= HTTP_MAX_URL_LEN)
        return ESP_ERR_INVALID_ARG;

    nvs_handle_t nvs_handle;
    if (nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle) != ESP_OK)
        return ESP_FAIL;

    esp_err_t err = nvs_set_str(nvs_handle, NVS_KEY_GAS_URL, new_url);
    if (err == ESP_OK)
        err = nvs_commit(nvs_handle);
    nvs_close(nvs_handle);

    if (err == ESP_OK)
    {
        strncpy(s_cached_url, new_url, HTTP_MAX_URL_LEN - 1);
        s_cached_url[HTTP_MAX_URL_LEN - 1] = '\0';
        s_is_initialized = true;
        ESP_LOGI(TAG, "URL Updated to: %s", s_cached_url);
    }
    return err;
}

/*
 * CẬP NHẬT: Thêm tham số `action` vào hàm GET và nối chuỗi URL
 */
esp_err_t _http_client_get(const char *action, char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
    {
        ESP_LOGE(TAG, "Client not initialized or URL missing");
        return ESP_ERR_INVALID_STATE;
    }

    char full_url[512];
    // Tự động xác định xem URL gốc đã có tham số chưa (chứa '?')
    const char *separator = strchr(s_cached_url, '?') ? "&" : "?";

    // Nối URL + MAC + Action
    snprintf(full_url, sizeof(full_url), "%s%sserial=%s&action=%s",
             s_cached_url, separator, _get_device_serial(), action ? action : "none");

    return _perform_manual_get(full_url, response_buf, response_len);
}

esp_err_t _http_client_post(const char *action, const char *post_data, char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
        return ESP_ERR_INVALID_STATE;
    if (!post_data)
        return ESP_ERR_INVALID_ARG;

    if (response_buf && response_len > 0)
    {
        response_buf[0] = '\0';
    }

    char full_url[512];
    const char *separator = strchr(s_cached_url, '?') ? "&" : "?";

    // Nối URL + MAC + Action cho lệnh POST
    snprintf(full_url, sizeof(full_url), "%s%sserial=%s&action=%s",
             s_cached_url, separator, _get_device_serial(), action ? action : "none");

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
    // Dùng full_url thay vì s_cached_url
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
            err = _perform_manual_get(redirect_url_buf, response_buf, response_len);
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
    _create_client_config(&config, "", HTTP_METHOD_POST, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "api_key", "mTFyfbQL3071Mwng14r7AyrNf033UVfN"); // 7TO66irKB9zBIGAjaH2L34zsjLA4jTyg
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

esp_err_t http_client_secure_download(const char *file_url, const char *file_path)
{
    if (!file_url || !file_path)
    {
        return ESP_ERR_INVALID_ARG;
    }

    ESP_LOGI(TAG, "Thực hiện tải file từ URL: %s", file_url);

    // Vì trong hệ thống của bạn đã có sẵn thư viện download_manager
    // chuyên trị việc tải file từ một link URL thẳng vào thẻ SD.
    // Nên chúng ta chỉ việc chuyển link từ Prompt.c sang đây là xong!
    esp_err_t err = dl_manager_secure_download(file_url, file_path);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Tải và ghi thẻ SD thành công: %s", file_path);
    }
    else
    {
        ESP_LOGE(TAG, "Lỗi tải file. Vui lòng kiểm tra lại IP máy tính và Python Server.");
    }

    return err;
}

esp_err_t http_client_promt_content(char *post_data, char *JSON_response)
{
    http_request_context_t ctx = {
        .buffer = JSON_response,
        .buffer_len = HTTP_MAX_JSON_SIZE,
        .redirect_url = NULL,
        .redirect_buf_len = 0};
    esp_http_client_config_t config;
    _create_client_config(&config, "",
                          HTTP_METHOD_POST, &ctx);
    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "x-goog-api-key", "AIzaSyBRr__ItUSPhwHpCYJvtkIdRiAZfdVT5-M");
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

esp_err_t http_client_get_url_from_gas(const char *email, char *out_url, size_t out_len)
{
    if (!email || !out_url || !s_is_initialized || s_cached_url[0] == '\0')
    {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "user_email", email);
    char *post_data = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);

    if (!post_data)
        return ESP_ERR_NO_MEM;

    char *response_buf = calloc(1, HTTP_MAX_JSON_SIZE);
    if (!response_buf)
    {
        free(post_data);
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Requesting sheet setup for email: %s", email);
    esp_err_t err = _http_client_post("setup", post_data, response_buf, HTTP_MAX_JSON_SIZE);
    free(post_data);

    if (err == ESP_OK)
    {
        cJSON *resp_json = cJSON_Parse(response_buf);
        if (resp_json)
        {
            cJSON *url_item = cJSON_GetObjectItem(resp_json, "sheet_url");
            if (cJSON_IsString(url_item) && (url_item->valuestring != NULL))
            {

                strncpy(out_url, url_item->valuestring, out_len - 1);
                out_url[out_len - 1] = '\0';

                nvs_handle_t nvs_handle;
                if (nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle) == ESP_OK)
                {
                    nvs_set_str(nvs_handle, NVS_KEY_SHEET_URL, out_url);
                    nvs_commit(nvs_handle);
                    nvs_close(nvs_handle);
                    ESP_LOGI(TAG, "Saved new Sheet URL to NVS: %s", out_url);
                }
            }
            else
            {
                ESP_LOGE(TAG, "Invalid JSON response from GAS");
                err = ESP_FAIL;
            }
            cJSON_Delete(resp_json);
        }
        else
        {
            ESP_LOGE(TAG, "Failed to parse GAS response");
            err = ESP_FAIL;
        }
    }

    free(response_buf);
    return err;
}

esp_err_t http_client_get_sheet_url(char *buf, size_t len)
{
    if (!buf || len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    buf[0] = '\0';

    nvs_handle_t nvs_handle;
    esp_err_t err = nvs_open(NVS_NS_SERVER, NVS_READONLY, &nvs_handle);

    if (err == ESP_OK)
    {
        size_t required_size = len;
        // Đọc giá trị từ key NVS_KEY_SHEET_URL
        err = nvs_get_str(nvs_handle, NVS_KEY_SHEET_URL, buf, &required_size);
        nvs_close(nvs_handle);

        if (err == ESP_OK && strlen(buf) > 0)
        {
            ESP_LOGI(TAG, "Loaded Sheet URL from NVS: %s", buf);
            return ESP_OK;
        }
        else
        {
            ESP_LOGD(TAG, "Sheet URL not found in NVS or is empty");
            return ESP_ERR_NOT_FOUND;
        }
    }
    else
    {
        ESP_LOGE(TAG, "Failed to open NVS to read Sheet URL: %s", esp_err_to_name(err));
        return err;
    }
}
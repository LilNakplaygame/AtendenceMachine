#include "http_cli.h"
#include <string.h>
#include <stdbool.h>
#include <ctype.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "cJSON.h"
#include <unistd.h>
#include <sys/stat.h>

static const char *TAG = "HTTP_Client";

#define NVS_NS_SERVER "server"
#define NVS_KEY_GAS_URL "gas_url"
#define NVS_SPEECH_URL "speech_url"
#define NVS_SPEECH_APIKEY "speech_apikey"

#define HTTP_TIMEOUT_MS 15000
#define HTTP_MAX_URL_LEN 512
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
    FILE *fp;
} http_request_context_t;

static char s_cached_url[HTTP_MAX_URL_LEN] = {0};
static bool s_is_initialized = false;

static char speech_api_url[HTTP_MAX_URL_LEN] = {0};
static char speech_api_key[HTTP_MAX_URL_LEN] = {0};

static bool _file_exists(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0);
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
        // ESP_LOGI(TAG, "BODY: %.*s", evt->data_len, (char *)evt->data);
        if (evt->data_len > 0)
        {
            // Nếu truyền vào fp thì lưu vào file
            if (ctx->fp)
            {
                fwrite(evt->data, 1, evt->data_len, ctx->fp);
            }
            // Nếu có buffer output thì lưu dữ liệu vào
            if (ctx && ctx->buffer && ctx->buffer_len > 0)
            {
                // Tính toán dung lượng còn lại: buffer_len - data_len - 1 (cho null terminator)
                size_t remain = ctx->buffer_len - ctx->data_len - 1;
                // Chỉ copy phần dữ liệu vừa đủ, tránh tràn buffer
                size_t copy_len = (evt->data_len < remain) ? evt->data_len : remain;

                if (copy_len > 0)
                {
                    memcpy(ctx->buffer + ctx->data_len, evt->data, copy_len);
                    ctx->data_len += copy_len;
                    ctx->buffer[ctx->data_len] = '\0'; // Luôn đảm bảo chuỗi kết thúc bằng null
                }
            }
            else
            {
                // Nếu không có buffer (hoặc user truyền NULL), log ra debug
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
        // GET thông thường cho phép thư viện tự xử lý redirect nếu muốn (nhưng ở đây ta quản lý thủ công cho chắc chắn với GAS)
        config->disable_auto_redirect = false;
    }
    else
    {
        // POST phải tắt auto redirect để ta hứng 302 và chuyển sang GET thủ công
        config->disable_auto_redirect = true;
    }

    config->event_handler = _http_event_handler;
    config->user_data = user_data;

    // Cấu hình SSL
    if (strncmp(url, "https", 5) == 0)
    {
        config->transport_type = HTTP_TRANSPORT_OVER_SSL;
        config->crt_bundle_attach = esp_crt_bundle_attach;
        config->skip_cert_common_name_check = false;
    }
}

/* --- PRIVATE: PERFORM MANUAL GET --- */
// Hàm này thực hiện GET và ghi kết quả vào buffer được truyền vào
static esp_err_t _perform_manual_get(const char *url, char *out_buf, size_t out_len)
{
    if (!url)
        return ESP_ERR_INVALID_ARG;

    // Reset buffer trước khi nhận dữ liệu mới
    if (out_buf && out_len > 0)
    {
        out_buf[0] = '\0';
    }

    http_request_context_t ctx = {
        .buffer = out_buf,
        .buffer_len = out_len,
        .data_len = 0,
        .redirect_url = NULL // GET không cần hứng redirect URL tiếp
    };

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
            // Dữ liệu đã nằm trong out_buf thông qua event handler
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

        if (err == ESP_OK)
        {
            s_is_initialized = true;
            ESP_LOGI(TAG, "Init OK. Loaded URL: %s", s_cached_url);
        }
        else
        {
            ESP_LOGW(TAG, "URL not found in NVS");
            s_cached_url[0] = '\0';
            s_is_initialized = true; // Vẫn tính là init xong, chờ update URL
        }

        // len = sizeof(speech_api_url);
        // err = nvs_get_str(nvs_handle, NVS_SPEECH_URL, speech_api_url, &len);

        // if (err == ESP_OK)
        // {
        //     s_is_initialized = true;
        //     ESP_LOGI(TAG, "Init OK. Loaded URL: %s", speech_api_url);
        // }
        // else
        // {
        //     ESP_LOGW(TAG, "URL not found in NVS");
        //     speech_api_url[0] = '\0';
        //     s_is_initialized = true; // Vẫn tính là init xong, chờ update URL
        // }

        // len = sizeof(speech_api_key);
        // err = nvs_get_str(nvs_handle, NVS_SPEECH_APIKEY, speech_api_key, &len);

        // if (err == ESP_OK)
        // {
        //     s_is_initialized = true;
        //     ESP_LOGI(TAG, "Init OK. Loaded URL: %s", speech_api_key);
        // }
        // else
        // {
        //     ESP_LOGW(TAG, "URL not found in NVS");
        //     speech_api_key[0] = '\0';
        //     s_is_initialized = true; // Vẫn tính là init xong, chờ update URL
        // }

        nvs_close(nvs_handle);
    }
    else
    {
        ESP_LOGE(TAG, "NVS Open Failed");
        s_is_initialized = true;
        s_cached_url[0] = '\0';
    }
    return ESP_OK;
}

esp_err_t _http_client_update_url(const char *new_url, const char *key)
{
    if (!new_url || strlen(new_url) >= HTTP_MAX_URL_LEN)
        return ESP_ERR_INVALID_ARG;

    nvs_handle_t nvs_handle;
    if (nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle) != ESP_OK)
        return ESP_FAIL;

    esp_err_t err = nvs_set_str(nvs_handle, key, new_url);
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
 * GET API: Wrapper gọi hàm _perform_manual_get
 */
esp_err_t _http_client_get(char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
    {
        ESP_LOGE(TAG, "Client not initialized or URL missing");
        return ESP_ERR_INVALID_STATE;
    }

    return _perform_manual_get(s_cached_url, response_buf, response_len);
}

esp_err_t _http_client_post(const char *post_data, char *response_buf, size_t response_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
        return ESP_ERR_INVALID_STATE;
    if (!post_data)
        return ESP_ERR_INVALID_ARG;

    // Reset buffer người dùng
    if (response_buf && response_len > 0)
    {
        response_buf[0] = '\0';
    }

    // Cấp phát Heap cho redirect URL để tránh tràn Stack
    char *redirect_url_buf = calloc(1, HTTP_REDIRECT_URL_BUF_SIZE);
    if (!redirect_url_buf)
    {
        ESP_LOGE(TAG, "No memory for redirect buffer");
        return ESP_ERR_NO_MEM;
    }

    // Context cho POST: Chỉ cần hứng Redirect URL, chưa cần ghi response body (thường body của 302 là HTML rác)
    http_request_context_t ctx = {
        .buffer = NULL, // POST 302 thường không chứa dữ liệu ta cần ở body, nên để NULL
        .buffer_len = 0,
        .data_len = 0,
        .redirect_url = redirect_url_buf,
        .redirect_buf_len = HTTP_REDIRECT_URL_BUF_SIZE};

    esp_http_client_config_t config;
    _create_client_config(&config, s_cached_url, HTTP_METHOD_POST, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        free(redirect_url_buf);
        return ESP_FAIL;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));

    ESP_LOGI(TAG, "POST Request --> %s", s_cached_url);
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

static esp_err_t _perform_manual_download_to_sdcard(const char *url, const char *file_path)
{
    if (!url || !file_path)
        return ESP_ERR_INVALID_ARG;
    printf("1");
    FILE *f = fopen(file_path, "wb");
    if (!f)
    {
        ESP_LOGE(TAG, "Failed to open file for writing: %s", file_path);
        return ESP_FAIL;
    }
    http_request_context_t ctx = {
        .buffer = NULL,
        .buffer_len = 0,
        .data_len = 0,
        .fp = f,
        .redirect_url = NULL};
    esp_http_client_config_t config;
    _create_client_config(&config, url, HTTP_METHOD_GET, &ctx);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    printf("2");

    if (!client)
    {
        fclose(f);
        return ESP_FAIL;
    }
    printf("3");

    ESP_LOGI(TAG, "Downloading to SD: %s", url);
    esp_err_t err = esp_http_client_perform(client);

    esp_http_client_cleanup(client);
    fclose(f);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Download completed successfully");
    }
    else
    {
        ESP_LOGE(TAG, "Download failed");
    }
    return err;
}

static esp_err_t http_client_post_and_save_to_sdcard(const char *post_data, const char *file_path)
{
    // if (!s_is_initialized || s_cached_url[0] == '\0')
    //     return ESP_ERR_INVALID_STATE;
    char *JSON_response = calloc(1, HTTP_MAX_JSON_SIZE);
    if (!JSON_response)
    {
        return ESP_ERR_NO_MEM;
    }
    http_request_context_t ctx = {
        .buffer = JSON_response,
        .buffer_len = HTTP_MAX_JSON_SIZE,
        .fp = NULL,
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
                err = _perform_manual_download_to_sdcard(audio_url, file_path);
            }
        }
    }
    else
    {
        ESP_LOGE(TAG, "POST failed. Status: %d", status_code);
        err = ESP_FAIL;
    }

    return err;
}

esp_err_t http_client_secure_download(const char *post_data, const char *file_path)
{
    esp_err_t err = ESP_FAIL;
    char backup_path[strlen(file_path) + 5];

    snprintf(backup_path, sizeof(backup_path), "%s.bak", file_path);
    ESP_LOGI(TAG, "--- Starting Secure Download Process ---");

    bool has_backup = false;
    if (_file_exists(file_path))
    {
        if (_file_exists(backup_path))
        {
            unlink(backup_path);
        }

        if (rename(file_path, backup_path) == 0)
        {
            ESP_LOGI(TAG, "created: %s", backup_path);
            has_backup = true;
        }
        else
        {
            ESP_LOGE(TAG, "failed to create backup file!");
        }
    }
    for (int i = 0; i < MAX_RETRY_DOWNLOAD; i++)
    {
        ESP_LOGI(TAG, "download attemp %d/%d", i + 1, MAX_RETRY_DOWNLOAD);
        err = http_client_post_and_save_to_sdcard(post_data, file_path);
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "download success!");
            break;
        }
        else
        {
            ESP_LOGW(TAG, "Attempt %d failed. Retrying in %d ms...", i + 1, RETRY_DELAY_MS);
            unlink(file_path);
            vTaskDelay(pdMS_TO_TICKS(RETRY_DELAY_MS));
        }
    }
    if (err == ESP_OK)
    {
        if (has_backup)
        {
            unlink(backup_path);
        }
    }
    else
    {
        ESP_LOGE(TAG, "all attemp download failed!");
        if (has_backup)
        {
            rename(backup_path, file_path);
        }
    }
    return err;
}

esp_err_t http_client_promt_content(char *post_data, char *JSON_response)
{
    http_request_context_t ctx = {
        .buffer = JSON_response,
        .buffer_len = HTTP_MAX_JSON_SIZE,
        .fp = NULL,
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
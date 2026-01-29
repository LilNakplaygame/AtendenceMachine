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

static const char *TAG = "HTTP_Client";

#define NVS_NS_SERVER "server"
#define NVS_KEY_GAS_URL "gas_url"
#define NVS_SPEECH_URL "speech_url"
#define NVS_SPEECH_APIKEY "speech_apikey"
#define NVS_KEY_GAS_MODE "gas_mode"
#define NVS_KEY_GAS_EMAIL "gas_email"

#define MASTER_GAS_URL "https://script.google.com/macros/s/YOUR_MASTER_SCRIPT_ID/exec"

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

static gas_mode_t s_current_mode = GAS_MODE_MANUAL;
static char s_current_email[64] = {0};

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
        // 1. Load URL cũ
        size_t len = sizeof(s_cached_url);
        if (nvs_get_str(nvs_handle, NVS_KEY_GAS_URL, s_cached_url, &len) == ESP_OK)
        {
            ESP_LOGI(TAG, "Init OK. Loaded URL: %s", s_cached_url);
        }
        else
        {
            s_cached_url[0] = '\0';
        }

        // 2. Load Mode (Auto/Manual) - PHẦN MỚI THÊM
        uint8_t mode_val = 0;
        if (nvs_get_u8(nvs_handle, NVS_KEY_GAS_MODE, &mode_val) == ESP_OK)
        {
            s_current_mode = (gas_mode_t)mode_val;
        }
        else
        {
            s_current_mode = GAS_MODE_MANUAL;
        }

        size_t email_len = sizeof(s_current_email);
        if (nvs_get_str(nvs_handle, NVS_KEY_GAS_EMAIL, s_current_email, &email_len) != ESP_OK)
        {
            s_current_email[0] = '\0';
        }

        nvs_close(nvs_handle);
        s_is_initialized = true;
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

esp_err_t _http_client_get(const char *url, char *response_buf, size_t response_len)
{
    const char *target_url = url;

    if (target_url == NULL)
    {
        if (!s_is_initialized || s_cached_url[0] == '\0')
        {
            ESP_LOGE(TAG, "Client not initialized or URL missing");
            return ESP_ERR_INVALID_STATE;
        }
        target_url = s_cached_url;
    }

    return _perform_manual_get(target_url, response_buf, response_len);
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

    http_request_context_t ctx = {
        .buffer = NULL,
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

    (client);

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

void http_client_get_url(char *buf, size_t len)
{
    if (buf && len > 0)
    {
        if (s_is_initialized && s_cached_url[0] != '\0')
        {
            strncpy(buf, s_cached_url, len - 1);
            buf[len - 1] = '\0';
        }
        else
        {
            buf[0] = '\0';
        }
    }
}

esp_err_t http_client_set_manual(const char *url)
{
    // 1. Lưu URL vào NVS (Sử dụng hàm có sẵn của bạn)
    esp_err_t err = _http_client_update_url(url);
    if (err != ESP_OK)
        return err;

    // 2. Lưu Mode Manual vào NVS
    nvs_handle_t nvs_handle;
    if (nvs_open(NVS_NS_SERVER, NVS_READWRITE, &nvs_handle) == ESP_OK)
    {
        nvs_set_u8(nvs_handle, NVS_KEY_GAS_MODE, GAS_MODE_MANUAL);
        nvs_commit(nvs_handle);
        nvs_close(nvs_handle);

        // Cập nhật biến RAM
        s_current_mode = GAS_MODE_MANUAL;
        s_current_email[0] = '\0'; // Xóa email cũ nếu có
    }
    return ESP_OK;
}

void http_client_get_google_config(google_config_t *config)
{
    if (!config)
        return;

    // Lấy URL hiện tại đang lưu
    http_client_get_url(config->url, sizeof(config->url));

    // Lấy Mode và Email từ biến static (đã load ở init)
    config->mode = s_current_mode;
    strncpy(config->email, s_current_email, sizeof(config->email));

    // Logic: Nếu URL dài hơn 10 ký tự thì coi như đã Config xong
    config->is_configured = (strlen(config->url) > 10);
}

esp_err_t http_client_generate_url_from_email(const char *email, char *out_url, size_t out_len)
{
    if (!email || !out_url)
        return ESP_ERR_INVALID_ARG;
    memset(out_url, 0, out_len);

    // 1. Tạo JSON payload gửi đi
    char post_data[128];
    snprintf(post_data, sizeof(post_data), "{\"action\":\"create\",\"email\":\"%s\"}", email);

    // 2. Buffer nhận JSON phản hồi
    char *json_resp = calloc(1, HTTP_MAX_JSON_SIZE);
    if (!json_resp)
        return ESP_ERR_NO_MEM;

    // 3. CHIÊU TRÁO URL (QUAN TRỌNG)
    // Backup URL hiện tại
    char backup_url[HTTP_MAX_URL_LEN];
    strncpy(backup_url, s_cached_url, HTTP_MAX_URL_LEN);

    // Gán URL của Master Script vào s_cached_url để hàm POST gửi đúng chỗ
    strncpy(s_cached_url, MASTER_GAS_URL, HTTP_MAX_URL_LEN);

    // Đánh dấu init để hàm POST không chặn
    bool was_initialized = s_is_initialized;
    s_is_initialized = true;

    // 4. GỌI HÀM POST CÓ SẴN CỦA BẠN
    ESP_LOGI(TAG, "Auto-Gen: Requesting URL for %s...", email);
    esp_err_t err = _http_client_post(post_data, json_resp, HTTP_MAX_JSON_SIZE);

    // 5. TRẢ LẠI URL CŨ NGAY LẬP TỨC (Restore)
    strncpy(s_cached_url, backup_url, HTTP_MAX_URL_LEN);
    s_is_initialized = was_initialized;

    if (err != ESP_OK)
    {
        free(json_resp);
        ESP_LOGE(TAG, "Auto-Gen: Request failed!");
        return err;
    }

    // 6. Parse JSON để lấy link mới
    ESP_LOGI(TAG, "Master Resp: %s", json_resp);
    cJSON *root = cJSON_Parse(json_resp);
    if (root)
    {
        cJSON *url_item = cJSON_GetObjectItem(root, "url");
        if (cJSON_IsString(url_item) && url_item->valuestring != NULL)
        {
            strncpy(out_url, url_item->valuestring, out_len - 1);

            // Lưu tạm email vào biến RAM để UI hiển thị lần sau
            strncpy(s_current_email, email, sizeof(s_current_email) - 1);
            // Lưu tạm mode Auto (nhưng chưa lưu NVS, chờ User bấm Save)
            s_current_mode = GAS_MODE_AUTO;

            err = ESP_OK;
        }
        else
        {
            ESP_LOGE(TAG, "JSON missing 'url' field");
            err = ESP_FAIL;
        }
        cJSON_Delete(root);
    }
    else
    {
        ESP_LOGE(TAG, "JSON Parse Error");
        err = ESP_FAIL;
    }

    free(json_resp);
    return err;
}
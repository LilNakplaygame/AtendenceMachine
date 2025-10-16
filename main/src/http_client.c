#include "http_client.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "HTTP_Client";

extern const uint8_t _binary_cert_ca_pem_start[] asm("_binary_cert_ca_pem_start");
extern const uint8_t _binary_cert_ca_pem_end[] asm("_binary_cert_ca_pem_end");

static esp_http_client_handle_t client = NULL;
static bool is_initialized = false;

esp_err_t http_client_init(char *url, int timeout_ms)
{
    if (url == NULL)
    {
        ESP_LOGE(TAG, "URL is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    if (is_initialized)
    {
        ESP_LOGW(TAG, "HTTP client already initialized, cleaning up first");
        http_client_cleanup();
    }

    ESP_LOGI(TAG, "Initializing HTTP client for URL: %s", url);

    bool is_https = (strncmp(url, "https://", 8) == 0);

    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = timeout_ms > 0 ? timeout_ms : HTTP_CLIENT_TIMEOUT,
        .keep_alive_enable = true,
        .buffer_size = 8192, // tăng buffer nhận (quan trọng cho Location dài)
        .buffer_size_tx = 4096,
        .disable_auto_redirect = true, // manual redirect
        .user_agent = "ESP32-AttendanceDevice/1.0",
        .is_async = false};

    if (is_https)
    {
        size_t cert_len = _binary_cert_ca_pem_end - _binary_cert_ca_pem_start;
        ESP_LOGI(TAG, "Using embedded certificate (%zu bytes)", cert_len);

        config.transport_type = HTTP_TRANSPORT_OVER_SSL;
        config.cert_pem = (const char *)_binary_cert_ca_pem_start;
        config.cert_len = cert_len;
        config.skip_cert_common_name_check = false;
        config.use_global_ca_store = false;
        config.crt_bundle_attach = NULL;
    }
    else
    {
        config.transport_type = HTTP_TRANSPORT_OVER_TCP;
        ESP_LOGI(TAG, "Using HTTP (insecure)");
    }

    client = esp_http_client_init(&config);
    if (client == NULL)
    {
        ESP_LOGE(TAG, "Failed to initialize HTTP client");
        return ESP_FAIL;
    }

    is_initialized = true;
    ESP_LOGI(TAG, "HTTP client initialized successfully");
    return ESP_OK;
}

// đọc toàn bộ body (cả chunked)
static void read_and_log_body(esp_http_client_handle_t client)
{
    char buf[512];
    int r;
    while ((r = esp_http_client_read(client, buf, sizeof(buf) - 1)) > 0)
    {
        buf[r] = 0;
        ESP_LOGI("HTTP_Client", "%s", buf);
    }
}

esp_err_t http_client_post(char *data)
{
    if (!data)
        return ESP_ERR_INVALID_ARG;
    if (!is_initialized || !client)
        return ESP_ERR_INVALID_STATE;

    size_t data_len = strlen(data);
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json, text/plain, */*");
    esp_http_client_set_header(client, "Cache-Control", "no-cache");
    esp_http_client_set_header(client, "Connection", "keep-alive");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_http_client_set_post_field(client, data, data_len);

    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK)
        return err;

    int status_code = esp_http_client_get_status_code(client);
    ESP_LOGI(TAG, "HTTP Response - Status: %d", status_code);

    // Thành công ngay
    if (status_code >= 200 && status_code < 300)
    {
        read_and_log_body(client);
        return ESP_OK;
    }

    // GAS: POST → 302 → GET Location
    if (status_code == 301 || status_code == 302 || status_code == 303)
    {
        char *loc_ptr = NULL;
        if (esp_http_client_get_header(client, "Location", &loc_ptr) == ESP_OK &&
            loc_ptr && loc_ptr[0])
        {

            char location[1024] = {0}; // Location của GAS rất dài
            strncpy(location, loc_ptr, sizeof(location) - 1);
            ESP_LOGW(TAG, "Redirect (%d) to: %s", status_code, location);

            esp_http_client_set_url(client, location);
            esp_http_client_set_method(client, HTTP_METHOD_GET);
            esp_http_client_set_post_field(client, NULL, 0);
            esp_http_client_set_header(client, "Accept-Encoding", "identity");

            err = esp_http_client_perform(client);
            if (err != ESP_OK)
                return err;

            int sc2 = esp_http_client_get_status_code(client);
            ESP_LOGI(TAG, "Redirected status: %d", sc2);

            read_and_log_body(client);

            return (sc2 >= 200 && sc2 < 300) ? ESP_OK : ESP_FAIL;
        }
        else
        {
            ESP_LOGE(TAG, "302 without Location → FAIL (check buffer_size/header)");
            return ESP_FAIL;
        }
    }

    return ESP_FAIL;
}

void http_client_cleanup(void)
{
    if (client != NULL && is_initialized)
    {
        esp_err_t ret = esp_http_client_cleanup(client);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "Failed to cleanup HTTP client: %s", esp_err_to_name(ret));
        }
        else
        {
            ESP_LOGI(TAG, "HTTP client cleanup successful");
        }
        client = NULL;
        is_initialized = false;
    }
    else
    {
        ESP_LOGW(TAG, "HTTP client already cleaned up or not initialized");
    }
}

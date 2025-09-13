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
        ESP_LOGW(TAG, "HTTP client already initialized");
        return ESP_OK;
    }

    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = timeout_ms,
        .cert_pem = (const char *)_binary_cert_ca_pem_start,
        .keep_alive_enable = true,  // Enable keep-alive for better performance
        .buffer_size = 2048,        // Increased buffer size for JSON
        .max_redirection_count = 3, // Reduced redirections
        .disable_auto_redirect = false,
        .user_agent = "ESP32-AttendanceDevice/1.0",
    };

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

esp_err_t http_client_post(char *data)
{
    if (data == NULL)
    {
        ESP_LOGE(TAG, "POST data is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    if (!is_initialized || client == NULL)
    {
        ESP_LOGE(TAG, "HTTP client not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    size_t data_len = strlen(data);
    ESP_LOGI(TAG, "Posting JSON data (%zu bytes)", data_len);

    // Set HTTP method and headers
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_post_field(client, data, data_len);

    // Perform the request
    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP POST failed: %s", esp_err_to_name(err));
        return err;
    }

    // Get response details
    int status_code = esp_http_client_get_status_code(client);
    int64_t content_length = esp_http_client_get_content_length(client);

    ESP_LOGI(TAG, "HTTP Response - Status: %d, Content-Length: %lld",
             status_code, content_length);

    // Check for successful response
    if (status_code >= 200 && status_code < 300)
    {
        ESP_LOGI(TAG, "✓ POST request successful (status: %d)", status_code);
        return ESP_OK;
    }
    else if (status_code == 302 || status_code == 301)
    {
        ESP_LOGI(TAG, "✓ POST request redirected (status: %d)", status_code);
        return ESP_OK;
    }
    else
    {
        ESP_LOGE(TAG, "✗ POST request failed with status: %d", status_code);
        return ESP_FAIL;
    }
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

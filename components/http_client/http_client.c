#include "http_client.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "HTTP_Client";

extern const uint8_t _binary_cert_ca_pem_start[] asm("_binary_cert_ca_pem_start");
extern const uint8_t _binary_cert_ca_pem_end[] asm("_binary_cert_ca_pem_end");

static esp_http_client_handle_t client;

esp_err_t http_client_init(char *url, int timeout_ms)
{
    if (url == NULL)
    {
        ESP_LOGE(TAG, "Ko co url");
        return ESP_ERR_INVALID_ARG;
    }
    esp_http_client_config_t config =
        {
            .url = url,
            .timeout_ms = timeout_ms,
            .cert_pem = (const char *)_binary_cert_ca_pem_start,
            .keep_alive_enable = false,
            .buffer_size = 1024,
            .max_redirection_count = 5,
            .disable_auto_redirect = true,
        };
    client = esp_http_client_init(&config);
    if (client == NULL)
    {
        ESP_LOGE(TAG, "Loi init http client");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t http_client_post(char *data)
{
    if (data == NULL)
    {
        ESP_LOGE(TAG, "Loi rong du lieu");
        return ESP_ERR_INVALID_ARG;
    }
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, data, strlen(data));
    esp_err_t ret = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    int64_t length = esp_http_client_get_content_length(client);
    ESP_LOGI(TAG, "Status: %d, length: %lld", status, length);
    if(status == 302 || status == 200)
    {
        ESP_LOGI(TAG, "Post thanh cong");
    }
    else
    {
        ESP_LOGE(TAG, "Loi post");
    }
    esp_err_t ret = esp_http_client_cleanup(client);
    if(ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Giai phong that bai");
        return ret;
    }
    ESP_LOGI(TAG, "Giai phong thanh cong");
    return ESP_OK;
}

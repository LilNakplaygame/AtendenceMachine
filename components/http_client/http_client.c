#include "http_client.h"
#include "esp_log.h"
#include <string.h>
#include "esp_crt_bundle.h"

static const char *TAG = "HTTP_Client";

static http_client_manager http_client_m = {0};

esp_err_t http_client_init(char *url, int timeout_ms)
{
    if (http_client_m.initialized == true)
    {
        ESP_LOGI(TAG, "Http client da dc init");
        return ESP_OK;
    }
    if (url == NULL)
    {
        ESP_LOGE(TAG, "Ko co url");
        return ESP_ERR_INVALID_ARG;
    }
    strncpy(http_client_m.url, url, sizeof(http_client_m.url) - 1);
    http_client_m.timeout_ms = timeout_ms;
    esp_http_client_config_t config =
        {
            .url = http_client_m.url,
            .timeout_ms = http_client_m.timeout_ms,
            .crt_bundle_attach = esp_crt_bundle_attach,
        };
    http_client_m.client = esp_http_client_init(&config);
    if (http_client_m.client == NULL)
    {
        ESP_LOGE(TAG, "Loi init http client");
        return ESP_FAIL;
    }
    http_client_m.initialized = true;
    return ESP_OK;
}

esp_err_t http_client_post(char *data)
{
    if (http_client_m.initialized == false)
    {
        ESP_LOGE(TAG, "Loi chua init http client");
        return ESP_ERR_INVALID_STATE;
    }
    if (data == NULL)
    {
        ESP_LOGE(TAG, "Loi rong du lieu");
        return ESP_ERR_INVALID_ARG;
    }
    esp_http_client_set_method(http_client_m.client, HTTP_METHOD_POST);
    esp_http_client_set_header(http_client_m.client, "Content-Type", "application/json");
    esp_http_client_set_post_field(http_client_m.client, data, strlen(data));
    esp_err_t ret = esp_http_client_perform(http_client_m.client);
    if (ret == ESP_OK)
    {
        ESP_LOGE(TAG, "Post du lieu thanh cong");
        return ESP_OK;
    }
    return ret;
}

void http_client_cleanup(void)
{
    if (http_client_m.client != NULL && http_client_m.initialized == true)
    {
        esp_err_t ret = esp_http_client_cleanup(http_client_m.client);
        if (ret == ESP_OK)
        {
            http_client_m.client = NULL;
            http_client_m.initialized = false;
            ESP_LOGI(TAG, "Giai phong thanh cong");
        }
        else
        {
            ESP_LOGE(TAG, "Giai thong that bai");
        }
    }
}
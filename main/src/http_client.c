#include "http_client.h"
#include "esp_log.h"
#include "esp_crt_bundle.h"
#include "nvs.h"
#include <string.h>
#include "esp_http_client.h"

static const char *TAG = "HTTP_Client";

#define NVS_NAMESPACE_SERVER "server"
#define NVS_KEY_GAS_URL "gas_url"
#define HTTP_BUFFER_SIZE_RX 8192
#define HTTP_BUFFER_SIZE_TX 4096
#define HTTP_BODY_CHUNK_SIZE 256
#define HTTP_URL_MAX_LEN 256
#define HTTP_CLIENT_TIMEOUT 15000

#define HTTP_CLIENT_TEST "https://example.com/"

static char s_cached_url[HTTP_URL_MAX_LEN] = {0};
static bool s_is_initialized = false;

typedef struct
{
    char *buf;
    size_t buf_len;
    size_t offset;
} http_resp_buf_t;

static inline bool is_https_url(const char *url)
{
    return (strncmp(url, "https://", 8) == 0);
}

static void read_and_log_body(esp_http_client_handle_t client)
{
    char buf[HTTP_BODY_CHUNK_SIZE];
    int total = 0;

    while (true)
    {
        int bytes_read = esp_http_client_read(client, buf, sizeof(buf) - 1);
        if (bytes_read <= 0)
        {
            break;
        }
        buf[bytes_read] = '\0';
        total += bytes_read;
    }

    if (total > 0)
    {
        ESP_LOGI(TAG, "Response body: %d bytes", total);
    }
}

static void configure_http_client(esp_http_client_config_t *config, const char *url)
{
    config->url = url;
    config->timeout_ms = HTTP_CLIENT_TIMEOUT;
    config->keep_alive_enable = false;
    config->user_agent = "ESP32-AttendanceDevice/1.0";
    config->is_async = false;

    if (is_https_url(url))
    {
        config->transport_type = HTTP_TRANSPORT_OVER_SSL;
        config->crt_bundle_attach = esp_crt_bundle_attach;
        config->skip_cert_common_name_check = false;
    }
    else
    {
        config->transport_type = HTTP_TRANSPORT_OVER_TCP;
    }
}

esp_err_t http_client_init(void)
{
    if (s_is_initialized)
    {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE_SERVER, NVS_READONLY, &nvs);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to open NVS: %s", esp_err_to_name(err));
        return err;
    }

    size_t len = sizeof(s_cached_url);
    err = nvs_get_str(nvs, NVS_KEY_GAS_URL, s_cached_url, &len);
    nvs_close(nvs);

    if (err == ESP_ERR_NVS_NOT_FOUND)
    {
        ESP_LOGE(TAG, "GAS URL not found in NVS");
        s_cached_url[0] = '\0';
        return err;
    }

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to read GAS URL: %s", esp_err_to_name(err));
        s_cached_url[0] = '\0';
        return err;
    }

    s_is_initialized = true;
    ESP_LOGI(TAG, "Initialized with URL: %s", s_cached_url);
    return ESP_OK;
}

esp_err_t http_client_post(const char *data)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
    {
        ESP_LOGE(TAG, "Not initialized or no URL configured");
        return ESP_ERR_INVALID_STATE;
    }

    if (!data)
    {
        ESP_LOGE(TAG, "POST data is NULL");
        return ESP_ERR_INVALID_ARG;
    }

    const size_t data_len = strlen(data);

    esp_http_client_config_t config = {
        .method = HTTP_METHOD_POST,
        .buffer_size = HTTP_BUFFER_SIZE_RX,
        .buffer_size_tx = HTTP_BUFFER_SIZE_TX,
        .disable_auto_redirect = true,
        .max_redirection_count = 5,
    };

    configure_http_client(&config, s_cached_url);
    // configure_http_client(&config, HTTP_CLIENT_TEST);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        ESP_LOGE(TAG, "Failed to init POST client");
        return ESP_FAIL;
    }

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json");
    esp_http_client_set_header(client, "Cache-Control", "no-cache");
    esp_http_client_set_post_field(client, data, data_len);

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "POST status: %d", status);
        if (status >= 200 && status < 400)
        {
            read_and_log_body(client);
        }
        else
        {
            ESP_LOGE(TAG, "HTTP error: %d", status);
            err = ESP_FAIL;
        }
    }
    else
    {
        ESP_LOGE(TAG, "POST failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return err;
}

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    http_resp_buf_t *resp = (http_resp_buf_t *)evt->user_data;

    if (evt->event_id == HTTP_EVENT_ON_DATA)
    {
        if (resp && resp->buf && resp->buf_len > 0 && evt->data && evt->data_len > 0)
        {
            size_t remain = resp->buf_len - 1 - resp->offset;
            size_t to_copy = (evt->data_len < remain) ? evt->data_len : remain;

            if (to_copy > 0)
            {
                memcpy(resp->buf + resp->offset, evt->data, to_copy);
                resp->offset += to_copy;
                resp->buf[resp->offset] = '\0';
            }
        }
    }

    return ESP_OK;
}

esp_err_t http_client_get(char *out_buf, size_t out_buf_len)
{
    if (!s_is_initialized || s_cached_url[0] == '\0')
    {
        ESP_LOGE(TAG, "Not initialized or no URL configured");
        return ESP_ERR_INVALID_STATE;
    }

    if (!out_buf || out_buf_len == 0)
    {
        ESP_LOGE(TAG, "Invalid output buffer");
        return ESP_ERR_INVALID_ARG;
    }

    out_buf[0] = '\0';

    http_resp_buf_t resp_buf = {
        .buf = out_buf,
        .buf_len = out_buf_len,
        .offset = 0,
    };

    esp_http_client_config_t config = {
        .method = HTTP_METHOD_GET,
        .buffer_size = 4096,
        .buffer_size_tx = 1024,
        .disable_auto_redirect = false,
        .max_redirection_count = 5,
        .event_handler = http_event_handler,
        .user_data = &resp_buf,
    };

    configure_http_client(&config, s_cached_url);
    // configure_http_client(&config, HTTP_CLIENT_TEST);

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        ESP_LOGE(TAG, "Failed to init GET client");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "HTTP GET to: %s", s_cached_url);
    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);

    esp_http_client_cleanup(client);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "GET failed: %s", esp_err_to_name(err));
        out_buf[0] = '\0';
        return err;
    }

    ESP_LOGI(TAG, "GET status: %d, body: %zu bytes", status, resp_buf.offset);

    return (status >= 200 && status < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t http_client_update_url(const char *new_url)
{
    if (!new_url || strlen(new_url) == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (strlen(new_url) >= HTTP_URL_MAX_LEN)
    {
        ESP_LOGE(TAG, "URL too long");
        return ESP_ERR_INVALID_SIZE;
    }

    strncpy(s_cached_url, new_url, HTTP_URL_MAX_LEN - 1);
    s_cached_url[HTTP_URL_MAX_LEN - 1] = '\0';

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE_SERVER, NVS_READWRITE, &nvs);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to open NVS for write: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_str(nvs, NVS_KEY_GAS_URL, s_cached_url);
    if (err == ESP_OK)
    {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "URL updated: %s", s_cached_url);
        s_is_initialized = true;
    }
    else
    {
        ESP_LOGE(TAG, "Failed to save URL: %s", esp_err_to_name(err));
    }

    return err;
}

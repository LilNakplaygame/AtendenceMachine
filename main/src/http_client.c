#include "http_client.h"
#include "esp_log.h"
#include <string.h>
#include "esp_crt_bundle.h"

static const char *TAG = "HTTP_Client";

extern const uint8_t _binary_cert_ca_pem_start[] asm("_binary_cert_ca_pem_start");
extern const uint8_t _binary_cert_ca_pem_end[] asm("_binary_cert_ca_pem_end");

static esp_http_client_handle_t client = NULL;
static bool is_initialized = false;

static void read_and_log_body(esp_http_client_handle_t client)
{
    const char *TAG_LOCAL = "HTTP_Client";
    char buf[256];
    int total = 0;

    while (1)
    {
        int r = esp_http_client_read(client, buf, sizeof(buf) - 1);
        if (r <= 0)
        {
            break; // hết data
        }
        buf[r] = '\0';
        ESP_LOGI(TAG_LOCAL, "HTTP body chunk (%d bytes): %s", r, buf);
        total += r;
    }

    ESP_LOGI(TAG_LOCAL, "HTTP body total length: %d bytes", total);
}

static int read_body_to_buffer(esp_http_client_handle_t client, char *out, size_t max_len)
{
    if (!out || max_len == 0)
        return 0;

    int total = 0;
    while (total < (int)max_len - 1)
    {
        int r = esp_http_client_read(client, out + total, max_len - 1 - total);
        if (r <= 0)
        {
            break;
        }
        total += r;
    }
    out[total] = '\0';
    return total;
}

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
        .keep_alive_enable = false,
        .buffer_size = 8192, // tăng buffer nhận (   trọng cho Location dài)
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

esp_err_t http_client_post(char *data)
{
    if (!data)
        return ESP_ERR_INVALID_ARG;
    if (!is_initialized || !client)
        return ESP_ERR_INVALID_STATE;

    const char *TAG_LOCAL = TAG;
    const size_t data_len = strlen(data);

    esp_http_client_method_t method = HTTP_METHOD_POST;
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_http_client_set_method(client, method));
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json, text/plain, */*");
    esp_http_client_set_header(client, "Cache-Control", "no-cache");
    esp_http_client_set_header(client, "Connection", "keep-alive");
    esp_http_client_set_header(client, "Accept-Encoding", "identity");
    esp_http_client_set_post_field(client, data, data_len);

    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG_LOCAL, "perform error: %s", esp_err_to_name(err));
        return err;
    }

    int status = esp_http_client_get_status_code(client);
    ESP_LOGI(TAG_LOCAL, "HTTP status: %d", status);

    if (status >= 200 && status < 400)
    {
        read_and_log_body(client);
        return ESP_OK;
    }

    ESP_LOGE(TAG_LOCAL, "Unexpected HTTP status: %d", status);
    read_and_log_body(client);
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

typedef struct
{
    char *buf;
    size_t buf_len;
    size_t offset;
} http_resp_buf_t;

static esp_err_t http_event_handler(esp_http_client_event_t *evt)
{
    http_resp_buf_t *resp = (http_resp_buf_t *)evt->user_data;

    switch (evt->event_id)
    {
    case HTTP_EVENT_ON_DATA:
        if (resp && resp->buf && resp->buf_len > 0 && evt->data && evt->data_len > 0)
        {
            size_t remain = resp->buf_len - 1 - resp->offset; // chừa 1 byte cho '\0'
            size_t to_copy = evt->data_len;
            if (to_copy > remain)
                to_copy = remain;

            if (to_copy > 0)
            {
                memcpy(resp->buf + resp->offset, evt->data, to_copy);
                resp->offset += to_copy;
                resp->buf[resp->offset] = '\0';
            }
        }
        break;

    default:
        break;
    }

    return ESP_OK;
}

esp_err_t http_client_get(char *out_buf, size_t out_buf_len)
{
    if (!out_buf || out_buf_len == 0)
        return ESP_ERR_INVALID_ARG;

    const char *TAG_LOCAL = "HTTP_Client_GET";
    out_buf[0] = '\0';

    bool is_https = (strncmp(HTTP_CLIENT_URL, "https://", 8) == 0);

    http_resp_buf_t resp_buf = {
        .buf = out_buf,
        .buf_len = out_buf_len,
        .offset = 0,
    };

    esp_http_client_config_t config = {
        .url = HTTP_CLIENT_URL,
        .method = HTTP_METHOD_GET,
        .timeout_ms = HTTP_CLIENT_TIMEOUT,
        .keep_alive_enable = false,
        .buffer_size = 4096,
        .buffer_size_tx = 1024,
        .disable_auto_redirect = false, // cho phép auto redirect
        .max_redirection_count = 5,
        .user_agent = "ESP32-AttendanceDevice/1.0",
        .is_async = false,
        .event_handler = http_event_handler,
        .user_data = &resp_buf,
    };

    if (is_https)
    {
        config.transport_type = HTTP_TRANSPORT_OVER_SSL;
        config.crt_bundle_attach = esp_crt_bundle_attach;
        config.skip_cert_common_name_check = false;
    }
    else
    {
        config.transport_type = HTTP_TRANSPORT_OVER_TCP;
    }

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
    {
        ESP_LOGE(TAG_LOCAL, "Failed to init HTTP client");
        return ESP_FAIL;
    }

    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG_LOCAL, "esp_http_client_perform failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        out_buf[0] = '\0';
        return err;
    }

    int status = esp_http_client_get_status_code(client);
    int64_t content_length = esp_http_client_get_content_length(client);

    ESP_LOGI(TAG_LOCAL,
             "Final HTTP status: %d, content_length=%" PRId64 ", body_len=%u",
             status, content_length, (unsigned)resp_buf.offset);

    esp_http_client_cleanup(client);

    if (status < 200 || status >= 300)
    {
        ESP_LOGW(TAG_LOCAL, "Non-2xx status, body (truncated) = %s", out_buf);
        return ESP_FAIL;
    }

    if (resp_buf.offset == 0)
    {
        ESP_LOGW(TAG_LOCAL, "Status=200 but body empty");
    }
    else
    {
        ESP_LOGI(TAG_LOCAL, "Body: %s", out_buf);
    }

    return ESP_OK;
}

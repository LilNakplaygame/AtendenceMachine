#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "http_cli.h"
#include "esp_log.h"
#include "cJSON.h"

typedef struct
{
    char *data;
    int len;
} response_data_t;

extern const char openai_root_cert_pem_start[] asm("_binary_openai_root_cert_pem_start");
extern const char openai_root_cert_pem_end[] asm("_binary_openai_root_cert_pem_end");

const char *TAG = "HTTP";
const char *POSTTAG = "HTTP POST";

esp_err_t client_event_post_handler(esp_http_client_event_handle_t evt)
{
    switch (evt->event_id)
    {
    case HTTP_EVENT_ON_CONNECTED:
        ESP_LOGI(POSTTAG, "ket noi thanh cong");
        break;
    case HTTP_EVENT_ON_HEADER:
        ESP_LOGI(POSTTAG, "header: %.*s", evt->data_len, (char *)evt->data);
        break;
    case HTTP_EVENT_ON_DATA:
        ESP_LOGI(POSTTAG, "dang nhan du lieu. len = %d", evt->data_len);
        printf("%s", (char *)evt->data);

        break;
    case HTTP_EVENT_ON_FINISH:
        ESP_LOGI(POSTTAG, "nhap du lieu hoan tat");
        break;
    case HTTP_EVENT_DISCONNECTED:
        ESP_LOGI(POSTTAG, "da ngat ket noi");
        break;
    case HTTP_EVENT_ERROR:
        ESP_LOGE(POSTTAG, "xay ra loi");
        break;
    default:
        break;
    }
    return ESP_OK;
}

void generate_image(char *prompt)
{
    char *ima_url = NULL;

    char *post_data = NULL;

    const char *width_str = "512";
    const char *height_str = "512";
    int post_data_len = 5 + strlen(prompt) + 7 + strlen(width_str) + 8 + strlen(height_str) + 1;

    post_data = (char *)malloc(post_data_len);

    if (post_data == NULL)
    {
        ESP_LOGE(TAG, "Loi malloc cho post_data");
        return;
    }
    snprintf(post_data, post_data_len, "text=%s&width=%s&height=%s", prompt, width_str, height_str);

    ESP_LOGI(TAG, "Post data: %s", post_data); // Log ra để kiểm tra

    esp_http_client_config_t client_post_cfg = {
        .url = "https://api.deepai.org/api/text2img",
        .method = HTTP_METHOD_POST,
        .event_handler = client_event_post_handler,
        .cert_pem = NULL,
    };

    esp_http_client_handle_t client = esp_http_client_init(&client_post_cfg);

    esp_http_client_set_header(client, "api-key", "88eb01d4-9813-4c69-93bd-1e4b5b242e17");
    esp_http_client_set_post_field(client, post_data, strlen(post_data));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK)
    {
        char *response_buffer = malloc(2048);
        int len = esp_http_client_read_response(client, response_buffer, 2048);
        if (len > 0)
        {
            ESP_LOGI(POSTTAG, "Nhap du lieu tra ve thanh cong");
            response_buffer[len] = '\0';

            cJSON *data_response = cJSON_Parse(response_buffer);
            if (data_response)
            {
                cJSON *output_url_item = cJSON_GetObjectItem(data_response, "output_url");

                if (output_url_item && cJSON_IsString(output_url_item))
                {
                    // Lấy giá trị chuỗi và sao chép nó
                    ima_url = strdup(output_url_item->valuestring);
                    ESP_LOGI(POSTTAG, "Nhan url image cua DeepAI thanh cong: %s", ima_url);
                }
                else
                {
                    ESP_LOGE(POSTTAG, "Khong tim thay key 'output_url' trong JSON");
                    // In ra nội dung JSON để debug nếu không tìm thấy
                    ESP_LOGD(POSTTAG, "Full Response: %s", response_buffer);
                }

                cJSON_Delete(data_response);
            }
            else
            {
                ESP_LOGE(POSTTAG, "Loi parse JSON. Response: %s", response_buffer);
            }
        }
        else
        {
            ESP_LOGE(POSTTAG, "Khong doc duoc response");
        }
        free(response_buffer);
    }
    free(post_data);
    esp_http_client_cleanup(client);
    printf("%s", ima_url);
}

esp_err_t client_event_get_handler(esp_http_client_event_handle_t evt)
{
    response_data_t *http_response_data = (response_data_t *)evt->user_data;
    switch (evt->event_id)
    {
    case HTTP_EVENT_ON_CONNECTED:
        ESP_LOGI(TAG, "ket noi thanh cong");
        break;
    case HTTP_EVENT_ON_HEADER:
        ESP_LOGI(TAG, "header: %.*s", evt->data_len, (char *)evt->data);
        break;
    case HTTP_EVENT_ON_DATA:
        ESP_LOGI(TAG, "dang nhan du lieu. len = %d", evt->data_len);
        int new_data_len = evt->data_len + http_response_data->len;
        char *temp = realloc(http_response_data->data, new_data_len);
        if (temp == NULL)
        {
            ESP_LOGE(TAG, "khong du bo nho de nhan them du lieu");
            free(http_response_data->data);
            return ESP_FAIL;
        }
        else
        {
            http_response_data->data = temp;
            memcpy(http_response_data->data + http_response_data->len, (char *)evt->data, evt->data_len);
            http_response_data->len = new_data_len;
        }
        break;
    case HTTP_EVENT_ON_FINISH:
        ESP_LOGI(TAG, "nhap du lieu hoan tat");
        printf("%.*s\n", http_response_data->len, http_response_data->data);
        free(http_response_data->data);
        break;
    case HTTP_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "da ngat ket noi");
        break;
    case HTTP_EVENT_ERROR:
        ESP_LOGE(TAG, "xay ra loi");
        break;
    default:
        break;
    }
    return ESP_OK;
}

void http_cli_fetch()
{
    response_data_t http_response_data = {
        .data = NULL,
        .len = 0};

    esp_http_client_config_t client_get_cfg = {
        .url = "https://jsonplaceholder.typicode.com/todos/1",
        .method = HTTP_METHOD_GET,
        .user_data = &http_response_data,
        .event_handler = client_event_get_handler,
        .cert_pem = NULL};

    esp_http_client_handle_t client = esp_http_client_init(&client_get_cfg);
    printf("Free heap: %ld bytes\n", esp_get_free_heap_size());
    esp_http_client_perform(client);
    esp_http_client_cleanup(client);
}

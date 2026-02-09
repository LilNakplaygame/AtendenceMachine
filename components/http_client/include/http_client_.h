#ifndef HTTP_CLIENT__H
#define HTTP_CLIENT__H

#include "esp_err.h"
#include <stddef.h>
#include <stdbool.h>
#include "cJSON.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define HTTP_MAX_URL_LEN 256

    esp_err_t _http_client_init(void);
    esp_err_t _http_client_post(const char *action, const char *post_data, char *response_buf, size_t response_len);
    esp_err_t _http_client_get(const char *action, char *response_buf, size_t response_len, size_t *out_bytes_received);
    esp_err_t _http_client_update_url(const char *new_url);
    esp_err_t http_client_secure_download(const char *post_data, const char *file_path);
    esp_err_t http_client_promt_content(char *post_data, char *JSON_response);
    esp_err_t http_client_get_master_url(char *buf, size_t len);
    esp_err_t http_client_set_master_url(const char *url);
    esp_err_t http_client_get_sheet_view_url(char *buf, size_t len);
    esp_err_t http_client_generate_url_from_email(const char *email, char *out_url, size_t out_len);
    bool http_client_post_single_log(char *json_payload);
    esp_err_t http_client_check_version(char *out_version, size_t out_len);
    esp_err_t http_client_fetch_csv(char **out_csv, size_t *out_len);
    bool http_client_post_logs_batch(const char *csv_data, size_t csv_len);
    esp_err_t http_client_fetch_csv_with_version(const char *current_version, char **out_csv, size_t *out_len);
#ifdef __cplusplus
}
#endif

#endif // HTTP_CLIENT_H
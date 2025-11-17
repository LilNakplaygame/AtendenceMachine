#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include "esp_err.h"
#include <stddef.h>

esp_err_t http_client_init(void);
esp_err_t http_client_post(const char *data);
esp_err_t http_client_get(char *out_buf, size_t out_buf_len);
esp_err_t http_client_update_url(const char *new_url);

#endif
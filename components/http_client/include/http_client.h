#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include "esp_err.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

    esp_err_t http_client_init(void);

    esp_err_t http_client_update_url(const char *new_url);

    esp_err_t firebase_client_get(const char *path, char *response_buf, size_t response_len);

    esp_err_t firebase_client_post(const char *path, const char *json_data, char *response_buf, size_t response_len);

    esp_err_t firebase_client_put(const char *path, const char *json_data, char *response_buf, size_t response_len);

#ifdef __cplusplus
}
#endif

#endif
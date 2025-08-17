#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include "esp_err.h"
#include "esp_http_client.h"
#include <stdint.h>
#include <stdbool.h>

#define URL_MAX_LEN 256
#define HTTP_CLIENT_URL "https://script.google.com/macros/s/AKfycbxX9AsS9-Mm_WxrbSGnBWNkJwPjyQk3gA6qvHvx1W2vhhzylVYkLxyGCrobU-Iry_gK/exec"
#define HTTP_CLIENT_TIMEOUT 5000

typedef struct
{
    esp_http_client_handle_t client;
    char url[URL_MAX_LEN];
    uint32_t timeout_ms;
    bool initialized;

} http_client_manager;

esp_err_t http_client_init(char *url, int timeout_ms);
esp_err_t http_client_post(char *data);
void http_client_cleanup(void);

#endif
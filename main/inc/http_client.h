#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include "esp_err.h"
#include "esp_http_client.h"
#include <stdint.h>
#include <stdbool.h>

#define URL_MAX_LEN 256
#define HTTP_CLIENT_URL "https://script.google.com/macros/s/AKfycby1wh0BYKWz9nod8DrfML7WUOWCgmUy_B_v724euIlpKYhAHM1OrVsJy926vKd851Zq/exec"
#define HTTP_CLIENT_TIMEOUT 15000 // Increased timeout for GAS

// Standard HTTP client functions
esp_err_t http_client_init(char *url, int timeout_ms);
esp_err_t http_client_post(char *data);
esp_err_t http_client_get(char *out_buf, size_t out_buf_len);
void http_client_cleanup(void);

#endif
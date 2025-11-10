#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include "esp_err.h"
#include "esp_http_client.h"
#include <stdint.h>
#include <stdbool.h>

#define URL_MAX_LEN 256
#define HTTP_CLIENT_URL "https://scri   pt.google.com/macros/s/AKfycbxvIr1DtDq_U8oCRs_ydddnctQw86P0OVmZlMYi3hEwyzUpJcvpQgwJiVOWheGZIC-r/exec"
#define HTTP_CLIENT_TIMEOUT 15000 // Increased timeout for GAS

// Standard HTTP client functions
esp_err_t http_client_init(char *url, int timeout_ms);
esp_err_t http_client_post(char *data);
void http_client_cleanup(void);

#endif
#ifndef HTTP_CLIENT_H
#define HTTP_CLIENT_H

#include "esp_err.h"
#include "esp_http_client.h"
#include <stdint.h>
#include <stdbool.h>

#define URL_MAX_LEN 256
#define HTTP_CLIENT_URL "https://script.google.com/macros/s/AKfycbyaorcY4tcfiSGzqIoO663S1TcmdQ5dbnjIKjwRsjW6zsJhMB9alCrUfmtoLWn_qLOd/exec"
#define HTTP_CLIENT_TIMEOUT 15000 // Increased timeout for GAS

// Standard HTTP client functions
esp_err_t http_client_init(char *url, int timeout_ms);
esp_err_t http_client_post(char *data);
void http_client_cleanup(void);

#endif
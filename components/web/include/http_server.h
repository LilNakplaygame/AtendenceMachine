#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include "esp_err.h"

esp_err_t start_webserver(void);

void stop_webserver(void);

#endif // HTTP_SERVER_H
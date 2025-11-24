#ifndef MDNS_HELPER_H
#define MDNS_HELPER_H

#include "esp_err.h"
#include <stdint.h>

esp_err_t mdns_helper_init(void);
esp_err_t mdns_helper_start_http(uint16_t port);
esp_err_t mdns_helper_restart_http(uint16_t port);
void mdns_helper_stop(void);

#endif

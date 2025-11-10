#ifndef MDNS_H
#define MDNS_H

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

esp_err_t mdns_start_once(void);
esp_err_t mdns_advertise_service_http(uint16_t port);
void mdns_stop(void);
esp_err_t mdns_restart(void);
bool mdns_is_running(void);

#endif

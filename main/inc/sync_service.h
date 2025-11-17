#ifndef SYNC_SERVIC_H
#define SYNC_SERVIC_H

#include "esp_err.h"

#define SYNC_SERVICE_DEFAULT_HOUR 23
#define SYNC_SERVICE_DEFAULT_MINUTE 0

esp_err_t sync_service_init(void);
esp_err_t sync_service_start(void);
esp_err_t sync_service_stop(void);
esp_err_t sync_service(void);
void deep_sleep_service(void);
esp_err_t sync_service_set_daily_time(uint8_t hour, uint8_t minute);

#endif

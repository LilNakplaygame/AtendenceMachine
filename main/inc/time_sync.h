#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include "esp_err.h"
#include <stdbool.h>
#include <time.h>

esp_err_t time_sync_invalid(uint32_t timeout_ms);

esp_err_t time_sync_blocking(uint32_t timeout_ms);

bool time_sync_is_synced(void);

time_t time_sync_get_last_ntp_ts(void);

bool time_sync_need_boot_sync(void);

void time_sync_init(void);

#endif

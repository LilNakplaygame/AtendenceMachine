#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include <stddef.h>
#include <time.h>
#include <stdbool.h>

void time_sync_init(void);
void time_sync_get_timestamp(char *buf, size_t buf_size);
time_t time_sync_get_current_time(void); // New API to get synchronized time_t
bool time_sync_is_synchronized(void);    // Check if time is synchronized

#endif
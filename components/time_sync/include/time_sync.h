#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include <stddef.h>

void time_sync_init(void);
void time_sync_get_timestamp(char *buf, size_t buf_size);

#endif
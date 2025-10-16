#ifndef LITTLEFS_LOGGER_H
#define LITTLEFS_LOGGER_H

#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

// Log entry structure
typedef struct
{
    uint32_t id;      // User/Card ID
    time_t timestamp; // Unix timestamp
} log_entry_t;

// Configuration
#define LITTLEFS_LOGGER_PARTITION_LABEL "storage"
#define LITTLEFS_LOGGER_BASE_PATH "/littlefs"
#define LITTLEFS_LOGGER_LOG_FILE "/littlefs/attendance.log"
#define LITTLEFS_LOGGER_MAX_ENTRIES 10000

esp_err_t littlefs_logger_init(void);
esp_err_t littlefs_logger_deinit(void);
esp_err_t littlefs_logger_add_entry(uint32_t id, time_t timestamp);
esp_err_t littlefs_logger_get_count(uint32_t *count);
esp_err_t littlefs_logger_read_entries(uint32_t start_index, uint32_t max_entries, log_entry_t *entries, uint32_t *read_count);
esp_err_t littlefs_logger_clear_all(void);
esp_err_t littlefs_logger_export_csv(char *buffer, size_t buffer_size, uint32_t start_index, uint32_t max_entries);
esp_err_t littlefs_read_all_logs(char *buffer, size_t buffer_size);
#endif // LITTLEFS_LOGGER_H

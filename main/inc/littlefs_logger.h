#ifndef LITTLEFS_LOGGER_H
#define LITTLEFS_LOGGER_H

#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include "esp_err.h"

typedef enum
{
    ATTENDANCE_TYPE_CARD = 0,
    ATTENDANCE_TYPE_FINGERPRINT = 1
} attendance_type_t;

typedef struct
{
    attendance_type_t type; // Card or Fingerprint
    uint32_t timestamp;     // Unix timestamp
    union
    {
        struct
        {
            char uid[20];    // Card UID (hex string)
            uint8_t uid_len; // UID length
        } card;
        struct
        {
            uint16_t finger_id;   // Fingerprint ID
            uint16_t match_score; // Match score
        } fingerprint;
    } data;
} attendance_record_t;

// Configuration
#define LITTLEFS_LOGGER_PARTITION_LABEL "storage"
#define LITTLEFS_LOGGER_BASE_PATH "/littlefs"
#define LITTLEFS_LOGGER_LOG_FILE "/littlefs/attendance.log"
#define LITTLEFS_LOGGER_MAX_ENTRIES 10000

esp_err_t littlefs_logger_init(void);
esp_err_t littlefs_logger_deinit(void);
esp_err_t littlefs_logger_log_attendance(const attendance_record_t *record);
esp_err_t littlefs_logger_get_count(uint32_t *count);
esp_err_t littlefs_logger_read_all_logs(char *buffer, size_t buffer_size);
esp_err_t littlefs_logger_clear_all(void);
bool littlefs_logger_has_logs(void);
esp_err_t littlefs_logger_export_csv(char *buffer, size_t buffer_size);

#endif // LITTLEFS_LOGGER_H

#ifndef LITTLEFS_LOGGERS_H
#define LITTLEFS_LOGGERS_H

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// 1. Định nghĩa cấu trúc dữ liệu (Giữ nguyên)
typedef enum
{
    ATTENDANCE_TYPE_CARD = 0,
    ATTENDANCE_TYPE_FINGERPRINT = 1
} attendance_type_t;

typedef struct
{
    attendance_type_t type;
    uint32_t timestamp; // Unix timestamp
    union
    {
        struct
        {
            char uid[20]; // Card UID (Hex string)
        } card;
        struct
        {
            uint16_t finger_id; // Fingerprint ID
            uint16_t score;     // Match score
        } fingerprint;
    } data;
} attendance_record_t;

// 2. Callback: Dữ liệu trả ra sẽ là chuỗi JSON (char*)
typedef bool (*log_processor_cb_t)(const char *json_line, void *ctx);

// 3. Cấu hình
#define LITTLEFS_PARTITION_LABEL "storage"
#define LITTLEFS_BASE_PATH "/littlefs"
#define LITTLEFS_LOG_FILE "/littlefs/attendance.bin" // Đổi đuôi .bin cho đúng bản chất
#define LITTLEFS_MAX_ENTRIES 5000                    // Lưu được nhiều hơn hẳn so với text

// 4. API
esp_err_t littlefs_loggers_init(void);
esp_err_t littlefs_loggers_deinit(void);

// Ghi struct xuống Flash (Binary)
esp_err_t littlefs_loggers_add(const attendance_record_t *record);

// Đếm số lượng (Siêu nhanh)
esp_err_t littlefs_loggers_get_count(uint32_t *count);

// Đọc Binary từ Flash -> Convert sang JSON -> Gọi callback
esp_err_t littlefs_loggers_process_logs(log_processor_cb_t cb, void *ctx);

// Xóa file
esp_err_t littlefs_loggers_clear(void);

#endif // LITTLEFS_LOGGER_H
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

#ifdef __cplusplus
extern "C"
{
#endif
// Configuration
#define LITTLEFS_LOGGER_PARTITION_LABEL "storage"
#define LITTLEFS_LOGGER_BASE_PATH "/littlefs"
#define LITTLEFS_LOGGER_LOG_FILE "/littlefs/attendance.log"
#define LITTLEFS_LOGGER_MAX_ENTRIES 10000

    /**
     * @brief Initialize LittleFS logger
     *
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_logger_init(void);

    /**
     * @brief Deinitialize LittleFS logger
     *
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_logger_deinit(void);

    /**
     * @brief Add a new log entry with ID and timestamp
     *
     * @param id User/Card ID
     * @param timestamp Unix timestamp (if 0, current time will be used)
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_logger_add_entry(uint32_t id, time_t timestamp);

    /**
     * @brief Get the number of log entries
     *
     * @param count Pointer to store the count
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_logger_get_count(uint32_t *count);

    /**
     * @brief Read log entries from a specific position
     *
     * @param start_index Starting index (0-based)
     * @param max_entries Maximum number of entries to read
     * @param entries Buffer to store entries
     * @param read_count Actual number of entries read
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_logger_read_entries(uint32_t start_index, uint32_t max_entries,
                                           log_entry_t *entries, uint32_t *read_count);

    /**
     * @brief Clear all log entries
     *
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_logger_clear_all(void);

    /**
     * @brief Get the latest log entry
     *
     * @param entry Pointer to store the latest entry
     * @return esp_err_t ESP_OK on success, ESP_ERR_NOT_FOUND if no entries
     */
    esp_err_t littlefs_logger_get_latest(log_entry_t *entry);

    /**
     * @brief Export logs to a string format (CSV)
     *
     * @param buffer Output buffer
     * @param buffer_size Size of output buffer
     * @param start_index Starting index
     * @param max_entries Maximum entries to export
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_logger_export_csv(char *buffer, size_t buffer_size,
                                         uint32_t start_index, uint32_t max_entries);

    /**
     * @brief Read all logs and format as JSON for syncing
     *
     * @param buffer Output buffer for JSON string
     * @param buffer_size Size of output buffer
     * @return esp_err_t ESP_OK on success
     */
    esp_err_t littlefs_read_all_logs(char *buffer, size_t buffer_size);

#ifdef __cplusplus
}
#endif

#endif // LITTLEFS_LOGGER_H

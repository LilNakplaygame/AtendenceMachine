#include "littlefs_logger.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#include <time.h>

static const char *TAG = "LITTLEFS_LOGGER";
static bool is_initialized = false;

esp_err_t littlefs_logger_init(void)
{
    if (is_initialized)
    {
        ESP_LOGW(TAG, "LittleFS logger already initialized");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing LittleFS logger");

    esp_vfs_littlefs_conf_t conf = {
        .base_path = LITTLEFS_LOGGER_BASE_PATH,
        .partition_label = LITTLEFS_LOGGER_PARTITION_LABEL,
        .format_if_mount_failed = true,
        .dont_mount = false,
    };

    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK)
    {
        if (ret == ESP_FAIL)
        {
            ESP_LOGE(TAG, "Failed to mount or format filesystem");
        }
        else if (ret == ESP_ERR_NOT_FOUND)
        {
            ESP_LOGE(TAG, "Failed to find LittleFS partition");
        }
        else
        {
            ESP_LOGE(TAG, "Failed to initialize LittleFS (%s)", esp_err_to_name(ret));
        }
        return ret;
    }

    size_t total = 0, used = 0;
    ret = esp_littlefs_info(conf.partition_label, &total, &used);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Partition size: total: %d, used: %d", total, used);
    }
    else
    {
        ESP_LOGE(TAG, "Failed to get LittleFS partition information (%s)", esp_err_to_name(ret));
    }

    is_initialized = true;
    ESP_LOGI(TAG, "LittleFS logger initialized successfully");
    return ESP_OK;
}

esp_err_t littlefs_logger_deinit(void)
{
    if (!is_initialized)
    {
        ESP_LOGW(TAG, "LittleFS logger not initialized");
        return ESP_OK;
    }

    esp_err_t ret = esp_vfs_littlefs_unregister(LITTLEFS_LOGGER_PARTITION_LABEL);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to unregister LittleFS (%s)", esp_err_to_name(ret));
        return ret;
    }

    is_initialized = false;
    ESP_LOGI(TAG, "LittleFS logger deinitialized");
    return ESP_OK;
}

esp_err_t littlefs_logger_add_entry(uint32_t id, time_t timestamp)
{
    if (!is_initialized)
    {
        ESP_LOGE(TAG, "LittleFS logger not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    // Use current time if timestamp is 0
    if (timestamp == 0)
    {
        timestamp = time(NULL);
    }

    log_entry_t entry = {
        .id = id,
        .timestamp = timestamp};

    // Open file in append mode
    FILE *f = fopen(LITTLEFS_LOGGER_LOG_FILE, "ab");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Failed to open log file for writing");
        return ESP_FAIL;
    }

    size_t written = fwrite(&entry, sizeof(log_entry_t), 1, f);
    fclose(f);

    if (written != 1)
    {
        ESP_LOGE(TAG, "Failed to write log entry");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Added log entry: ID=%u, timestamp=%lld", (unsigned int)entry.id, (long long)entry.timestamp);
    return ESP_OK;
}

esp_err_t littlefs_logger_get_count(uint32_t *count)
{
    if (!is_initialized)
    {
        ESP_LOGE(TAG, "LittleFS logger not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (count == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    struct stat st;
    if (stat(LITTLEFS_LOGGER_LOG_FILE, &st) != 0)
    {
        // File doesn't exist, count is 0
        *count = 0;
        return ESP_OK;
    }

    *count = st.st_size / sizeof(log_entry_t);
    return ESP_OK;
}

esp_err_t littlefs_logger_read_entries(uint32_t start_index, uint32_t max_entries,
                                       log_entry_t *entries, uint32_t *read_count)
{
    if (!is_initialized)
    {
        ESP_LOGE(TAG, "LittleFS logger not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (entries == NULL || read_count == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    *read_count = 0;

    FILE *f = fopen(LITTLEFS_LOGGER_LOG_FILE, "rb");
    if (f == NULL)
    {
        ESP_LOGW(TAG, "Log file doesn't exist");
        return ESP_OK; // No entries to read
    }

    // Seek to the starting position
    if (fseek(f, start_index * sizeof(log_entry_t), SEEK_SET) != 0)
    {
        ESP_LOGE(TAG, "Failed to seek to start position");
        fclose(f);
        return ESP_FAIL;
    }

    // Read entries
    size_t entries_read = fread(entries, sizeof(log_entry_t), max_entries, f);
    fclose(f);

    *read_count = entries_read;
    ESP_LOGI(TAG, "Read %u entries starting from index %u", (unsigned int)entries_read, (unsigned int)start_index);
    return ESP_OK;
}

esp_err_t littlefs_logger_clear_all(void)
{
    if (!is_initialized)
    {
        ESP_LOGE(TAG, "LittleFS logger not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (unlink(LITTLEFS_LOGGER_LOG_FILE) != 0)
    {
        ESP_LOGW(TAG, "Log file doesn't exist or failed to delete");
    }

    ESP_LOGI(TAG, "All log entries cleared");
    return ESP_OK;
}

esp_err_t littlefs_logger_get_latest(log_entry_t *entry)
{
    if (!is_initialized)
    {
        ESP_LOGE(TAG, "LittleFS logger not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (entry == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t count;
    esp_err_t ret = littlefs_logger_get_count(&count);
    if (ret != ESP_OK)
    {
        return ret;
    }

    if (count == 0)
    {
        return ESP_ERR_NOT_FOUND;
    }

    // Read the last entry
    uint32_t read_count;
    ret = littlefs_logger_read_entries(count - 1, 1, entry, &read_count);
    if (ret != ESP_OK || read_count == 0)
    {
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t littlefs_logger_export_csv(char *buffer, size_t buffer_size,
                                     uint32_t start_index, uint32_t max_entries)
{
    if (!is_initialized)
    {
        ESP_LOGE(TAG, "LittleFS logger not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (buffer == NULL || buffer_size == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    // Allocate temporary buffer for entries
    log_entry_t *entries = malloc(max_entries * sizeof(log_entry_t));
    if (entries == NULL)
    {
        ESP_LOGE(TAG, "Failed to allocate memory for entries");
        return ESP_ERR_NO_MEM;
    }

    uint32_t read_count;
    esp_err_t ret = littlefs_logger_read_entries(start_index, max_entries, entries, &read_count);
    if (ret != ESP_OK)
    {
        free(entries);
        return ret;
    }

    // Build CSV string
    int offset = 0;
    offset += snprintf(buffer + offset, buffer_size - offset, "ID,Timestamp,DateTime\n");

    for (uint32_t i = 0; i < read_count && offset < buffer_size - 1; i++)
    {
        struct tm *timeinfo = localtime(&entries[i].timestamp);
        char time_str[32];
        strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", timeinfo);

        offset += snprintf(buffer + offset, buffer_size - offset,
                           "%u,%lld,%s\n",
                           (unsigned int)entries[i].id,
                           (long long)entries[i].timestamp,
                           time_str);
    }

    free(entries);
    ESP_LOGI(TAG, "Exported %u entries to CSV", (unsigned int)read_count);
    return ESP_OK;
}

esp_err_t littlefs_read_all_logs(char *buffer, size_t buffer_size)
{
    if (!buffer || buffer_size == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!is_initialized)
    {
        return ESP_ERR_INVALID_STATE;
    }

    // Get total count of logs
    uint32_t total_count;
    esp_err_t ret = littlefs_logger_get_count(&total_count);
    if (ret != ESP_OK || total_count == 0)
    {
        buffer[0] = '\0';
        return ESP_OK; // No logs to read is not an error
    }

    // Read all entries
    log_entry_t *entries = malloc(total_count * sizeof(log_entry_t));
    if (!entries)
    {
        return ESP_ERR_NO_MEM;
    }

    uint32_t read_count;
    ret = littlefs_logger_read_entries(0, total_count, entries, &read_count);
    if (ret != ESP_OK)
    {
        free(entries);
        return ret;
    }

    // Create JSON array
    cJSON *logs_array = cJSON_CreateArray();
    if (!logs_array)
    {
        free(entries);
        return ESP_ERR_NO_MEM;
    }

    for (uint32_t i = 0; i < read_count; i++)
    {
        cJSON *log_obj = cJSON_CreateObject();
        if (!log_obj)
        {
            cJSON_Delete(logs_array);
            free(entries);
            return ESP_ERR_NO_MEM;
        }

        cJSON_AddStringToObject(log_obj, "type", "search");
        cJSON_AddNumberToObject(log_obj, "finger_id", entries[i].id);

        // Format timestamp as ISO 8601 string
        struct tm *timeinfo = gmtime(&entries[i].timestamp);
        char timestamp_str[32];
        strftime(timestamp_str, sizeof(timestamp_str), "%Y-%m-%dT%H:%M:%SZ", timeinfo);
        cJSON_AddStringToObject(log_obj, "timestamp", timestamp_str);

        cJSON_AddItemToArray(logs_array, log_obj);
    }

    // Convert to string
    char *json_string = cJSON_PrintUnformatted(logs_array);
    if (!json_string)
    {
        cJSON_Delete(logs_array);
        free(entries);
        return ESP_ERR_NO_MEM;
    }

    // Copy to buffer
    size_t json_len = strlen(json_string);
    if (json_len >= buffer_size)
    {
        strncpy(buffer, json_string, buffer_size - 1);
        buffer[buffer_size - 1] = '\0';
    }
    else
    {
        strcpy(buffer, json_string);
    }

    // Cleanup
    free(json_string);
    cJSON_Delete(logs_array);
    free(entries);

    ESP_LOGI(TAG, "Read %u logs as JSON", (unsigned int)read_count);
    return ESP_OK;
}

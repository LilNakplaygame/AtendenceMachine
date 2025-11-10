#include "littlefs_logger.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>
#include <time.h>

static const char *TAG = "LittleFS_Logger";
static bool is_initialized = false;
static SemaphoreHandle_t fs_mutex = NULL;

esp_err_t littlefs_logger_init(void)
{
    if (is_initialized)
    {
        ESP_LOGW(TAG, "Already initialized");
        return ESP_OK;
    }
    fs_mutex = xSemaphoreCreateMutex();
    if (fs_mutex == NULL)
    {
        ESP_LOGE(TAG, "Failed to create mutex");
        return ESP_ERR_NO_MEM;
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
        ESP_LOGE(TAG, "Failed to mount LittleFS: %s", esp_err_to_name(ret));
        vSemaphoreDelete(fs_mutex);
        fs_mutex = NULL;
        return ret;
    }

    size_t total = 0, used = 0;
    ret = esp_littlefs_info(conf.partition_label, &total, &used);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Partition size: total: %d, used: %d", total, used);
    }

    is_initialized = true;
    ESP_LOGI(TAG, "LittleFS logger initialized successfully");
    return ESP_OK;
}

esp_err_t littlefs_logger_deinit(void)
{
    if (!is_initialized)
    {
        return ESP_OK;
    }

    esp_err_t ret = esp_vfs_littlefs_unregister(LITTLEFS_LOGGER_PARTITION_LABEL);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to unmount: %s", esp_err_to_name(ret));
        return ret;
    }
    if (fs_mutex != NULL)
    {
        vSemaphoreDelete(fs_mutex);
        fs_mutex = NULL;
    }
    is_initialized = false;
    ESP_LOGI(TAG, "LittleFS logger deinitialized");
    return ESP_OK;
}

esp_err_t littlefs_logger_log_attendance(const attendance_record_t *record)
{
    if (!is_initialized || record == NULL)
    {
        ESP_LOGE(TAG, "Invalid state or null record");
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(fs_mutex, pdMS_TO_TICKS(5000)) != pdTRUE)
    {
        ESP_LOGE(TAG, "Failed to take mutex");
        return ESP_ERR_TIMEOUT;
    }

    char json_line[256];
    int len = 0;

    if (record->type == ATTENDANCE_TYPE_CARD)
    {
        // Thẻ RFID
        len = snprintf(json_line, sizeof(json_line),
                       "{\"type\":\"search\",\"sort\":\"rfid\","
                       "\"time\":%lu,\"uid\":\"%s\"}\n",
                       (unsigned long)record->timestamp,
                       record->data.card.uid);
    }
    else if (record->type == ATTENDANCE_TYPE_FINGERPRINT)
    {
        // Vân tay
        len = snprintf(json_line, sizeof(json_line),
                       "{\"type\":\"search\",\"sort\":\"fingerprint\","
                       "\"time\":%lu,\"id\":%d}\n",
                       (unsigned long)record->timestamp,
                       record->data.fingerprint.finger_id);
    }
    else
    {
        ESP_LOGE(TAG, "Unknown attendance type: %d", record->type);
        xSemaphoreGive(fs_mutex);
        return ESP_ERR_INVALID_ARG;
    }

    FILE *f = fopen(LITTLEFS_LOGGER_LOG_FILE, "a");
    if (f == NULL)
    {
        ESP_LOGE(TAG, "Failed to open log file");
        xSemaphoreGive(fs_mutex);
        return ESP_ERR_NOT_FOUND;
    }

    size_t written = fwrite(json_line, 1, len, f);
    fclose(f);

    xSemaphoreGive(fs_mutex);

    if (written != (size_t)len)
    {
        ESP_LOGE(TAG, "Failed to write complete log entry");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Logged: %s", json_line);
    return ESP_OK;
}

esp_err_t littlefs_logger_get_count(uint32_t *count)
{
    if (!is_initialized || count == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(fs_mutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        ESP_LOGE(TAG, "Failed to take mutex");
        return ESP_ERR_TIMEOUT;
    }
    FILE *f = fopen(LITTLEFS_LOGGER_LOG_FILE, "r");
    if (f == NULL)
    {
        *count = 0;
        xSemaphoreGive(fs_mutex);
        return ESP_OK;
    }

    uint32_t line_count = 0;
    char ch;
    int yield_counter = 0;

    while ((ch = fgetc(f)) != EOF)
    {
        if (ch == '\n')
        {
            line_count++;
        }
        if (++yield_counter >= 100)
        {
            vTaskDelay(1); // ← QUAN TRỌNG!
            yield_counter = 0;
        }
    }

    fclose(f);
    xSemaphoreGive(fs_mutex);

    *count = line_count;
    ESP_LOGI(TAG, "Total entries: %lu", (unsigned long)line_count);
    return ESP_OK;
}

esp_err_t littlefs_logger_read_all_logs(char *buffer, size_t buffer_size)
{
    if (!is_initialized || buffer == NULL || buffer_size == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (xSemaphoreTake(fs_mutex, pdMS_TO_TICKS(5000)) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    FILE *f = fopen(LITTLEFS_LOGGER_LOG_FILE, "r");
    if (f == NULL)
    {
        ESP_LOGW(TAG, "No log file found");
        buffer[0] = '\0';
        xSemaphoreGive(fs_mutex);
        return ESP_OK;
    }

    // Create JSON array
    cJSON *logs_array = cJSON_CreateArray();
    if (!logs_array)
    {
        fclose(f);
        xSemaphoreGive(fs_mutex);
        return ESP_ERR_NO_MEM;
    }

    // Read line by line
    char line[256];
    while (fgets(line, sizeof(line), f) != NULL)
    {
        // Parse JSON line
        cJSON *log_obj = cJSON_Parse(line);
        if (log_obj)
        {
            cJSON_AddItemToArray(logs_array, log_obj);
        }
    }

    fclose(f);

    // Convert to string
    char *json_string = cJSON_PrintUnformatted(logs_array);
    if (!json_string)
    {
        cJSON_Delete(logs_array);
        xSemaphoreGive(fs_mutex);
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
    xSemaphoreGive(fs_mutex);

    ESP_LOGI(TAG, "Read all logs as JSON array");
    return ESP_OK;
}

esp_err_t littlefs_logger_clear_all(void)
{
    if (!is_initialized)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(fs_mutex, pdMS_TO_TICKS(5000)) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }
    int ret = unlink(LITTLEFS_LOGGER_LOG_FILE);

    xSemaphoreGive(fs_mutex);

    if (ret == 0)
    {
        ESP_LOGI(TAG, "All logs cleared");
        return ESP_OK;
    }
    else
    {
        ESP_LOGW(TAG, "Log file doesn't exist or failed to delete");
        return ESP_OK; // Not an error if file doesn't exist
    }
}

bool littlefs_logger_has_logs(void)
{
    if (!is_initialized)
    {
        return false;
    }

    struct stat st;
    if (stat(LITTLEFS_LOGGER_LOG_FILE, &st) == 0)
    {
        return st.st_size > 0;
    }
    return false;
}

esp_err_t littlefs_logger_export_csv(char *buffer, size_t buffer_size)
{
    if (!is_initialized || buffer == NULL || buffer_size == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (xSemaphoreTake(fs_mutex, pdMS_TO_TICKS(5000)) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    FILE *f = fopen(LITTLEFS_LOGGER_LOG_FILE, "r");
    if (f == NULL)
    {
        buffer[0] = '\0';
        xSemaphoreGive(fs_mutex);
        return ESP_OK;
    }

    // CSV Header (simplified)
    int offset = 0;
    offset += snprintf(buffer + offset, buffer_size - offset,
                       "Type,Timestamp,DateTime,UID/FingerID\n");

    // Read and parse each line
    char line[256];
    while (fgets(line, sizeof(line), f) != NULL && offset < buffer_size - 1)
    {
        cJSON *log_obj = cJSON_Parse(line);
        if (!log_obj)
            continue;

        cJSON *type = cJSON_GetObjectItem(log_obj, "type");
        cJSON *time_obj = cJSON_GetObjectItem(log_obj, "time");

        if (!type || !time_obj)
        {
            cJSON_Delete(log_obj);
            continue;
        }

        time_t timestamp = (time_t)time_obj->valueint;
        struct tm timeinfo;
        localtime_r(&timestamp, &timeinfo);
        char time_str[32];
        strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &timeinfo);

        if (strcmp(type->valuestring, "card") == 0)
        {
            cJSON *uid = cJSON_GetObjectItem(log_obj, "uid");
            offset += snprintf(buffer + offset, buffer_size - offset,
                               "Card,%lu,%s,%s\n",
                               (unsigned long)timestamp,
                               time_str,
                               uid ? uid->valuestring : "N/A");
        }
        else if (strcmp(type->valuestring, "finger") == 0)
        {
            cJSON *id = cJSON_GetObjectItem(log_obj, "id");
            offset += snprintf(buffer + offset, buffer_size - offset,
                               "Fingerprint,%lu,%s,%d\n",
                               (unsigned long)timestamp,
                               time_str,
                               id ? id->valueint : 0);
        }

        cJSON_Delete(log_obj);
    }

    fclose(f);
    xSemaphoreGive(fs_mutex);

    ESP_LOGI(TAG, "Exported logs to CSV");
    return ESP_OK;
}

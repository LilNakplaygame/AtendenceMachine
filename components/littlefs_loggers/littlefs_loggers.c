#include "littlefs_loggers.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/unistd.h>

static const char *TAG = "LFS_LOG";
static bool is_initialized = false;
static SemaphoreHandle_t fs_mutex = NULL;

// Kích thước cố định của 1 bản ghi (Quan trọng)
static const size_t RECORD_SIZE = sizeof(attendance_record_t);

static bool take_mutex()
{
    return xSemaphoreTake(fs_mutex, pdMS_TO_TICKS(2000)) == pdTRUE;
}

static void give_mutex()
{
    xSemaphoreGive(fs_mutex);
}

esp_err_t littlefs_loggers_init(void)
{
    if (is_initialized)
        return ESP_OK;

    fs_mutex = xSemaphoreCreateMutex();
    if (!fs_mutex)
        return ESP_ERR_NO_MEM;

    esp_vfs_littlefs_conf_t conf = {
        .base_path = LITTLEFS_BASE_PATH,
        .partition_label = LITTLEFS_PARTITION_LABEL,
        .format_if_mount_failed = true,
        .dont_mount = false,
    };

    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Mount Failed: %s", esp_err_to_name(ret));
        vSemaphoreDelete(fs_mutex);
        return ret;
    }

    is_initialized = true;
    ESP_LOGI(TAG, "LFS Init. Record Size: %d bytes", RECORD_SIZE);
    return ESP_OK;
}

esp_err_t littlefs_loggers_deinit(void)
{
    if (!is_initialized)
        return ESP_OK;
    esp_vfs_littlefs_unregister(LITTLEFS_PARTITION_LABEL);
    vSemaphoreDelete(fs_mutex);
    is_initialized = false;
    return ESP_OK;
}

// ============================================================
// GHI LOG (Lưu Binary - Nhanh & Gọn)
// ============================================================
esp_err_t littlefs_loggers_add(const attendance_record_t *record)
{
    if (!is_initialized || !record)
        return ESP_ERR_INVALID_STATE;

    // 1. Kiểm tra dung lượng (Cực nhanh nhờ stat)
    struct stat st;
    if (stat(LITTLEFS_LOG_FILE, &st) == 0)
    {
        if (st.st_size >= (LITTLEFS_MAX_ENTRIES * RECORD_SIZE))
        {
            ESP_LOGW(TAG, "Storage Full! Size: %ld", st.st_size);
            return ESP_ERR_NO_MEM;
        }
    }

    if (!take_mutex())
        return ESP_ERR_TIMEOUT;

    // "ab" = Append Binary
    FILE *f = fopen(LITTLEFS_LOG_FILE, "ab");
    if (f == NULL)
    {
        give_mutex();
        return ESP_FAIL;
    }

    // Ghi thẳng struct vào Flash
    fwrite(record, RECORD_SIZE, 1, f);

    fclose(f);
    give_mutex();

    ESP_LOGI(TAG, "Logged Binary. TS: %lu", (unsigned long)record->timestamp);
    return ESP_OK;
}

// ============================================================
// ĐẾM LOG (Phép chia O(1) - Không cần loop)
// ============================================================
esp_err_t littlefs_loggers_get_count(uint32_t *count)
{
    *count = 0;
    if (!is_initialized)
        return ESP_ERR_INVALID_STATE;
    if (!take_mutex())
        return ESP_ERR_TIMEOUT;

    struct stat st;
    if (stat(LITTLEFS_LOG_FILE, &st) == 0)
    {
        // Tổng số log = Kích thước file / Kích thước 1 struct
        *count = (uint32_t)(st.st_size / RECORD_SIZE);
    }

    give_mutex();
    return ESP_OK;
}

esp_err_t littlefs_loggers_process_logs(log_processor_cb_t cb, void *ctx)
{
    if (!is_initialized || !cb)
        return ESP_ERR_INVALID_ARG;
    if (!take_mutex())
        return ESP_ERR_TIMEOUT;

    FILE *f = fopen(LITTLEFS_LOG_FILE, "rb"); // "rb" = Read Binary
    if (f == NULL)
    {
        give_mutex();
        return ESP_OK; // File chưa có
    }

    attendance_record_t temp;
    char json_buffer[128]; // Buffer tạo JSON
    bool keep_processing = true;

    // Đọc từng struct (RECORD_SIZE bytes)
    while (fread(&temp, RECORD_SIZE, 1, f) == 1)
    {

        // --- CONVERT TO JSON TẠI ĐÂY ---
        if (temp.type == ATTENDANCE_TYPE_CARD)
        {
            snprintf(json_buffer, sizeof(json_buffer),
                     // Thêm "action":"search" vào đầu chuỗi JSON
                     "{\"action\":\"search\",\"type\":\"card\",\"ts\":%lu,\"uid\":\"%s\"}",
                     (unsigned long)temp.timestamp,
                     temp.data.card.uid);
        }
        else
        {
            snprintf(json_buffer, sizeof(json_buffer),
                     // Thêm "action":"search" vào đây nữa
                     "{\"action\":\"search\",\"type\":\"finger\",\"ts\":%lu,\"id\":%d}",
                     (unsigned long)temp.timestamp,
                     temp.data.fingerprint.finger_id);
        }
        // Gọi callback với chuỗi JSON
        if (!cb(json_buffer, ctx))
        {
            keep_processing = false;
            break;
        }

        taskYIELD(); // Nhường CPU
    }

    fclose(f);
    give_mutex();
    return keep_processing ? ESP_OK : ESP_FAIL;
}

esp_err_t littlefs_loggers_clear(void)
{
    if (!is_initialized)
        return ESP_ERR_INVALID_STATE;
    if (!take_mutex())
        return ESP_ERR_TIMEOUT;

    unlink(LITTLEFS_LOG_FILE);
    ESP_LOGW(TAG, "Log file deleted");

    give_mutex();
    return ESP_OK;
}
#include "sync_service.h"
#include "littlefs_logger.h"
#include "http_client.h"
#include "mywifi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "cJSON.h"
#include <time.h>
#include <string.h>
#include "time_sync.h"
#include "esp_sleep.h"
#include "gpio.h"

static const char *TAG = "SYNC_SERVICE";

static esp_timer_handle_t s_sync_timer = NULL;
static bool s_is_syncing = false;

static uint8_t s_sync_hour = SYNC_SERVICE_DEFAULT_HOUR;
static uint8_t s_sync_minute = SYNC_SERVICE_DEFAULT_MINUTE;

static uint64_t calculate_seconds_until_daily_time(void);
static esp_err_t schedule_next_daily_sync(void);

static esp_err_t sync_run(bool allow_deep_sleep);

static uint64_t calculate_seconds_until_daily_time(void)
{
    time_t now;
    time(&now);
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);

    uint32_t current_sec = timeinfo.tm_hour * 3600 + timeinfo.tm_min * 60 + timeinfo.tm_sec;

    uint32_t target_sec = s_sync_hour * 3600 + s_sync_minute * 60;

    uint64_t wait_sec;
    if (target_sec > current_sec)
    {
        wait_sec = target_sec - current_sec;
        ESP_LOGI(TAG,
                 "Next sync: TODAY at %02u:%02u (in %.1f hours)",
                 s_sync_hour, s_sync_minute,
                 wait_sec / 3600.0);
    }
    else
    {
        wait_sec = (86400 - current_sec) + target_sec;
        ESP_LOGI(TAG,
                 "Next sync: TOMORROW at %02u:%02u (in %.1f hours)",
                 s_sync_hour, s_sync_minute,
                 wait_sec / 3600.0);
    }

    return wait_sec;
}

static esp_err_t schedule_next_daily_sync(void)
{
    if (s_sync_timer == NULL)
    {
        ESP_LOGE(TAG, "schedule_next_daily_sync called but timer is NULL");
        return ESP_ERR_INVALID_STATE;
    }

    // Dù timer đang chạy hay không, stop trước cho chắc
    esp_err_t stop_ret = esp_timer_stop(s_sync_timer);
    if (stop_ret != ESP_OK && stop_ret != ESP_ERR_INVALID_STATE)
    {
        // ESP_ERR_INVALID_STATE ở đây nghĩa là timer chưa start → bỏ qua
        ESP_LOGW(TAG, "Failed to stop sync timer: %s", esp_err_to_name(stop_ret));
    }

    uint64_t wait_sec = calculate_seconds_until_daily_time();

    esp_err_t ret = esp_timer_start_once(s_sync_timer, wait_sec * 1000000ULL);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to schedule next daily sync: %s", esp_err_to_name(ret));
    }
    else
    {
        ESP_LOGI(TAG, "Next daily sync scheduled in %.1f hours",
                 wait_sec / 3600.0);
    }

    return ret;
}

static esp_err_t sync_run(bool daily_sync)
{
    if (s_is_syncing)
    {
        ESP_LOGW(TAG, "Sync already in progress, skipping...");
        return ESP_ERR_INVALID_STATE;
    }

    s_is_syncing = true;
    char *logs_json = NULL;
    esp_err_t ret = ESP_OK;

    ESP_LOGI(TAG, "Starting %s sync...",
             daily_sync ? "daily" : "manual");

    if (daily_sync)
    {
        ret = wifi_connect_blocking(8000);
        if (ret != ESP_OK)
        {
            ESP_LOGW(TAG, "wifi_connect_blocking failed: %s, skip sync",
                     esp_err_to_name(ret));
            goto cleanup;
        }
        if (!is_internet_connected())
        {
            ESP_LOGW(TAG, "No internet connection, sync aborted");
            ret = ESP_FAIL;
            goto cleanup;
        }
    }
    // 1) Test internet

    // 2) NTP trước khi upload (không bắt buộc phải thành công)
    ESP_LOGI(TAG, "Syncing NTP before upload...");
    esp_err_t ntp_ret = time_sync_blocking(4000); // timeout 4 giây
    if (ntp_ret != ESP_OK)
    {
        ESP_LOGW(TAG, "NTP sync failed (timeout or error), continue with current time");
    }

    // 3) Không có log thì thôi
    if (!littlefs_logger_has_logs())
    {
        ESP_LOGI(TAG, "No logs to sync");
        ret = ESP_OK;
        goto cleanup;
    }

    // 4) Đọc log vào buffer
    logs_json = (char *)malloc(16384);
    if (!logs_json)
    {
        ESP_LOGE(TAG, "Memory allocation failed");
        ret = ESP_ERR_NO_MEM;
        goto cleanup;
    }

    ret = littlefs_logger_read_all_logs(logs_json, 16384);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to read logs: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    ESP_LOGI(TAG, "📦 Logs to sync: %s", logs_json);

    // 5) Gửi lên GAS
    ret = http_client_init(HTTP_CLIENT_URL, HTTP_CLIENT_TIMEOUT);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP init failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    ret = http_client_post(logs_json);
    http_client_cleanup();

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP POST failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    ESP_LOGI(TAG, "Sync successful!");

    // 6) Xoá log cũ sau khi upload thành công
    ret = littlefs_logger_clear_all();
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Old logs cleared");
    }
    else
    {
        ESP_LOGW(TAG, "Failed to clear logs: %s", esp_err_to_name(ret));
        // vẫn coi sync là thành công, chỉ log cảnh báo
        ret = ESP_OK;
    }

cleanup:
    if (logs_json)
    {
        free(logs_json);
    }
    s_is_syncing = false;

    // Hẹn cho lần sync ngày mai (dù là auto hay manual, nếu timer đang chạy)
    schedule_next_daily_sync();

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "✅ SYNC DONE (ret = %s)", esp_err_to_name(ret));
    ESP_LOGI(TAG, "========================================");

    // Chỉ daily mới được phép deep sleep
    if (daily_sync)
    {
        if (gpio_enable_ext0_wakeup_on_button() != ESP_OK)
        {
            // Nếu fail, không ngủ nữa
            ESP_LOGE(TAG, "Enable button wakeup failed, not entering deep sleep");
            return ret;
        }

        ESP_LOGI(TAG,
                 "Entering deep sleep, press button on GPIO %d to wake up",
                 WAKE_BUTTON_GPIO);

        // Không bao giờ return
        esp_deep_sleep_start();
    }

    return ret;
}

static void sync_timer_callback(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "DAILY SYNC TRIGGERED");
    ESP_LOGI(TAG, "========================================");

    // daily sync → cho phép deep sleep sau khi xong
    (void)sync_run(true);
}

esp_err_t sync_service_force_now(void)
{
    ESP_LOGI(TAG, "FORCE SYNC TRIGGERED (manual / web)");

    // Manual sync → KHÔNG deep sleep
    return sync_run(false);
}

esp_err_t sync_service_init(void)
{
    if (s_sync_timer != NULL)
    {
        ESP_LOGW(TAG, "Sync service already initialized");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing daily sync service...");

    esp_timer_create_args_t timer_args = {
        .callback = sync_timer_callback,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "daily_sync_timer"};

    esp_err_t ret = esp_timer_create(&timer_args, &s_sync_timer);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create timer: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "Sync service initialized");
    return ESP_OK;
}

esp_err_t sync_service_start(void)
{
    if (s_sync_timer == NULL)
    {
        ESP_LOGE(TAG, "Sync service not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "Starting daily sync service at %02u:%02u...",
             s_sync_hour, s_sync_minute);

    return schedule_next_daily_sync();
}

esp_err_t sync_service_stop(void)
{
    if (s_sync_timer != NULL)
    {
        esp_err_t ret = esp_timer_stop(s_sync_timer);
        if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE)
        {
            ESP_LOGW(TAG, "Failed to stop sync timer: %s", esp_err_to_name(ret));
        }
        ESP_LOGI(TAG, "Sync service stopped");
    }
    return ESP_OK;
}

esp_err_t sync_service_set_daily_time(uint8_t hour, uint8_t minute)
{
    if (hour > 23 || minute > 59)
    {
        ESP_LOGE(TAG, "Invalid time %u:%u", hour, minute);
        return ESP_ERR_INVALID_ARG;
    }

    s_sync_hour = hour;
    s_sync_minute = minute;

    ESP_LOGI(TAG, "Daily sync time set to %02u:%02u", hour, minute);

    if (s_sync_timer != NULL)
    {
        esp_timer_stop(s_sync_timer);
        schedule_next_daily_sync();
    }

    return ESP_OK;
}

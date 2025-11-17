#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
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
static TaskHandle_t s_sync_run_task = NULL;
static volatile bool s_is_syncing = false;

static uint8_t s_sync_hour = SYNC_SERVICE_DEFAULT_HOUR;
static uint8_t s_sync_minute = SYNC_SERVICE_DEFAULT_MINUTE;

static uint64_t calculate_seconds_until_daily_time(void);
static esp_err_t schedule_next_daily_sync(void);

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

esp_err_t sync_service(void)
{
    ESP_LOGI(TAG, "SYNC SERVICE TRIGGERED (manual / timer)");

    if (s_is_syncing)
    {
        ESP_LOGW(TAG, "Sync already in progress, skipping...");
        return ESP_ERR_INVALID_STATE;
    }

    s_is_syncing = true;
    char *logs_json = NULL;
    esp_err_t ret = ESP_OK;

    ESP_LOGI(TAG, "Starting sync...");

    // 1) Kết nối Wi-Fi
    ret = wifi_connect_blocking(8000);
    if (ret != ESP_OK)
    {
        ESP_LOGW(TAG, "wifi_connect_blocking failed: %s, skip sync",
                 esp_err_to_name(ret));
        goto cleanup;
    }

    // 2) Test internet
    if (!is_internet_connected())
    {
        ESP_LOGW(TAG, "No internet connection, sync aborted");
        ret = ESP_FAIL;
        goto cleanup;
    }

    ESP_LOGI(TAG, "Syncing NTP before upload...");
    esp_err_t ntp_ret = time_sync_blocking(4000);
    if (ntp_ret != ESP_OK)
    {
        ESP_LOGW(TAG, "NTP sync failed (timeout or error), continue with current time");
    }

    if (!littlefs_logger_has_logs())
    {
        ESP_LOGI(TAG, "No logs to sync");
        ret = ESP_OK;
        goto cleanup;
    }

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

    ESP_LOGI(TAG, "Logs to sync: %s", logs_json);

    ret = http_client_post(logs_json);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP POST failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    ESP_LOGI(TAG, "Sync successful!");

    ret = littlefs_logger_clear_all();
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Old logs cleared");
    }
    else
    {
        ESP_LOGW(TAG, "Failed to clear logs: %s", esp_err_to_name(ret));
        ret = ESP_OK;
    }

cleanup:
    if (logs_json)
    {
        free(logs_json);
    }
    s_is_syncing = false;

    ESP_LOGI(TAG, "SYNC SERVICE DONE, ret = %s", esp_err_to_name(ret));
    return ret;
}

void deep_sleep_service(void)
{
    ESP_LOGI(TAG, "Deep sleep service requested");

    esp_err_t err = gpio_enable_ext0_wakeup_on_button();
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Enable button wakeup failed: %s", esp_err_to_name(err));
        return;
    }

    ESP_LOGI(TAG,
             "Entering deep sleep, press button on GPIO %d to wake up",
             WAKE_BUTTON_GPIO);

    // Sẽ không bao giờ return
    esp_deep_sleep_start();
}

static void sync_run_task(void *arg)
{
    if (s_is_syncing)
    {
        ESP_LOGW(TAG, "Sync already running, skip.");
        s_sync_run_task = NULL;
        vTaskDelete(NULL);
    }
    s_is_syncing = true;

    ESP_LOGI(TAG, "==== DAILY SYNC (one-shot) started ====");
    esp_err_t ret = sync_service();
    if (ret == ESP_OK)
        ESP_LOGI(TAG, "Daily sync succeeded");
    else
        ESP_LOGE(TAG, "Daily sync failed: %s", esp_err_to_name(ret));

    // Lên lịch lần sau
    schedule_next_daily_sync();

    s_is_syncing = false;
    s_sync_run_task = NULL;
    vTaskDelete(NULL);
}

static void sync_timer_callback(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "DAILY SYNC TRIGGERED (timer callback)");

    if (s_sync_run_task || s_is_syncing)
    {
        ESP_LOGW(TAG, "Sync worker already active, skip spawn");
        return;
    }

    BaseType_t ok = xTaskCreate(
        sync_run_task,   // task function
        "sync_run_once", // name
        6 * 1024,        // stack (HTTP/JSON thường cần 6–8KB)
        NULL,            // arg
        5,               // priority vừa
        &s_sync_run_task // out handle
    );
    if (ok != pdPASS)
    {
        ESP_LOGE(TAG, "Failed to create sync_run_once task");
    }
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

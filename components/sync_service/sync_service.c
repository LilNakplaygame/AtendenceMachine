#include "sync_service.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "driver/gpio.h"
#include <time.h>
#include <sys/time.h>
#include <string.h>

/* --- MODULES --- */
#include "data_sync.h" // <--- Module mới quản lý việc gửi dữ liệu
#include "time_sync.h"
#include "wifi_manager.h"

static const char *TAG = "Sync_Manager";

/* --- CONFIGURATION --- */
#define STARTUP_TASK_STACK_SIZE 4096
#define DAILY_TASK_STACK_SIZE 6144
#define WIFI_CONNECT_TIMEOUT_MS 15000 // Tăng timeout lên chút cho ổn định
#define NTP_SYNC_TIMEOUT_MS 60000

static esp_timer_handle_t s_timer_handle = NULL;
static TaskHandle_t s_worker_task_handle = NULL;

static volatile bool s_is_sync_running = false;
static volatile bool s_is_time_reliable = false;
static volatile bool s_pending_sleep_request = false;

static uint8_t s_sched_h = SYNC_SERVICE_DEFAULT_HOUR;
static uint8_t s_sched_m = SYNC_SERVICE_DEFAULT_MINUTE;

static uint64_t get_next_schedule_delay_us(void)
{
    time_t now;
    time(&now);
    struct tm t;
    localtime_r(&now, &t);

    uint32_t current_sec = t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;
    uint32_t target_sec = s_sched_h * 3600 + s_sched_m * 60;

    uint32_t diff_sec = 0;
    if (target_sec > current_sec)
    {
        diff_sec = target_sec - current_sec;
    }
    else
    {
        diff_sec = (86400 - current_sec) + target_sec;
    }

    ESP_LOGI(TAG, "Next DAILY SYNC scheduled in %.2f hours", diff_sec / 3600.0);
    return (uint64_t)diff_sec * 1000000ULL;
}

static void schedule_timer(void)
{
    if (s_timer_handle)
    {
        esp_timer_stop(s_timer_handle);
        esp_timer_start_once(s_timer_handle, get_next_schedule_delay_us());
    }
}

static void time_sync_task(void *arg)
{
    ESP_LOGW(TAG, ">>> BOOT SYNC: System time invalid. Starting sync...");

    time_sync_init();
    wifi_manager_retain();

    if (wifi_manager_wait_connected(WIFI_CONNECT_TIMEOUT_MS) != ESP_OK)
    {
        ESP_LOGE(TAG, "Boot Sync Fail: No WiFi connection.");
        goto exit_task;
    }

    if (!wifi_manager_is_internet_connected())
    {
        ESP_LOGE(TAG, "Abort: WiFi Connected but NO INTERNET Access.");
        goto exit_task;
    }

    if (time_sync_wait(NTP_SYNC_TIMEOUT_MS) != ESP_OK)
    {
        ESP_LOGE(TAG, "Boot Sync Fail: NTP Timeout.");
        goto exit_task;
    }

    ESP_LOGI(TAG, ">>> BOOT SUCCESS: Time updated! Now: %lld", (long long)time(NULL));
    s_is_time_reliable = true;
    schedule_timer();
exit_task:
    wifi_manager_release();
    vTaskDelete(NULL);
}

// --- TASK SYNC CHÍNH (Đã cập nhật sử dụng data_sync) ---
static void sync_task(void *arg)
{
    int source_type = (int)arg;
    // source_type:
    // 0 = Auto (Timer) -> Ngủ sau khi xong
    // 1 = Web Request -> Không ngủ
    // 2 = Push (Enroll) -> Không ngủ (để user còn thao tác tiếp)

    bool auto_sleep = (source_type == 0);

    s_is_sync_running = true;
    ESP_LOGI(TAG, ">>> SYNC SESSION STARTED (Source: %d)...", source_type);

    wifi_manager_retain(); // Giữ Wifi

    // 1. Kiểm tra Wifi
    if (wifi_manager_wait_connected(WIFI_CONNECT_TIMEOUT_MS) != ESP_OK)
    {
        ESP_LOGE(TAG, "Abort: No WiFi.");
        goto exit_task;
    }

    // 2. Sync Time (nếu cần)
    time_sync_init();
    if (!s_is_time_reliable)
    {
        time_sync_wait(5000);
    }
    else
    {
        s_is_time_reliable = true;
    }

    // 3. THỰC HIỆN SYNC DỮ LIỆU (Gọi module data_sync)
    // Hàm này sẽ tự động gửi Enroll trước, sau đó gửi Logs
    esp_err_t err = data_sync_execute_process();

    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Data Sync Process Finished.");
    }
    else
    {
        ESP_LOGE(TAG, "Data Sync Process encountered errors: %d", err);
    }

exit_task:
    wifi_manager_release(); // Thả Wifi
    s_is_sync_running = false;
    s_worker_task_handle = NULL;

    ESP_LOGI(TAG, ">>> SYNC SESSION ENDED.");

    // Xử lý Deep Sleep
    if (s_pending_sleep_request)
    {
        ESP_LOGW(TAG, "Pending Sleep Request detected! Executing SLEEP now.");
        wifi_manager_stop();
        vTaskDelay(pdMS_TO_TICKS(100)); // Delay nhẹ để log in ra hết
        esp_deep_sleep_start();
    }
    else if (auto_sleep)
    {
        ESP_LOGI(TAG, "Auto-Sync done. Going to Deep Sleep...");
        wifi_manager_stop();
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_deep_sleep_start();
    }

    vTaskDelete(NULL);
}

static void timer_callback(void *arg)
{
    ESP_LOGI(TAG, "Timer Event: Triggering daily sync!");
    sync_service_trigger_now();
}

/* --- PUBLIC API --- */

esp_err_t sync_service_init(void)
{
    if (s_timer_handle)
        return ESP_OK;

    time_sync_init();

    esp_timer_create_args_t timer_args = {
        .callback = timer_callback,
        .name = "daily_sync_timer"};
    return esp_timer_create(&timer_args, &s_timer_handle);
}

esp_err_t sync_service_start(void)
{
    if (!s_timer_handle)
        return ESP_ERR_INVALID_STATE;

    if (time_sync_needs_update())
    {
        ESP_LOGW(TAG, "Clock invalid/Stale. Starting Time Fix Task...");
        s_is_time_reliable = false;
        xTaskCreate(time_sync_task, "boot_fix", STARTUP_TASK_STACK_SIZE, NULL, 5, NULL);
    }
    else
    {
        ESP_LOGI(TAG, "Clock valid (RTC). Ready immediately.");
        s_is_time_reliable = true;
        schedule_timer();
    }
    return ESP_OK;
}

esp_err_t sync_service_stop(void)
{
    if (s_timer_handle)
        esp_timer_stop(s_timer_handle);
    return ESP_OK;
}

// 1. Trigger Tự động (Auto Timer) -> Sync xong sẽ NGỦ
esp_err_t sync_service_trigger_now(void)
{
    if (s_is_sync_running)
        return ESP_OK;

    // Arg = 0: Auto Mode
    BaseType_t ret = xTaskCreate(sync_task, "auto_sync", DAILY_TASK_STACK_SIZE, (void *)0, 5, &s_worker_task_handle);

    return (ret == pdPASS) ? ESP_OK : ESP_FAIL;
}

// 2. Trigger từ Web -> Sync xong KHÔNG NGỦ
esp_err_t sync_service_trigger_from_web(void)
{
    if (s_is_sync_running)
    {
        ESP_LOGW(TAG, "Web request rejected: Sync is running.");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, ">>> WEB COMMAND: Creating 'web_sync' task...");
    // Arg = 1: Web Mode
    BaseType_t ret = xTaskCreate(sync_task, "web_sync", DAILY_TASK_STACK_SIZE, (void *)1, 5, &s_worker_task_handle);

    return (ret == pdPASS) ? ESP_OK : ESP_FAIL;
}

// 3. Trigger từ chức năng Enroll (Push) -> Sync xong KHÔNG NGỦ (để user còn làm tiếp)
esp_err_t sync_service_trigger_push(void)
{
    if (s_is_sync_running)
    {
        ESP_LOGI(TAG, "Sync already running. Data will be included in current batch.");
        return ESP_OK;
    }

    ESP_LOGI(TAG, ">>> PUSH COMMAND: Triggering immediate sync...");
    // Arg = 2: Push Mode
    BaseType_t ret = xTaskCreate(sync_task, "push_sync", DAILY_TASK_STACK_SIZE, (void *)2, 5, &s_worker_task_handle);

    return (ret == pdPASS) ? ESP_OK : ESP_FAIL;
}

esp_err_t sync_service_set_schedule(uint8_t hour, uint8_t minute)
{
    if (hour > 23 || minute > 59)
        return ESP_ERR_INVALID_ARG;
    s_sched_h = hour;
    s_sched_m = minute;
    if (esp_timer_is_active(s_timer_handle))
    {
        schedule_timer();
    }
    return ESP_OK;
}

bool sync_service_is_time_valid(void)
{
    return s_is_time_reliable;
}

void sync_service_enter_deep_sleep(void)
{
    if (s_is_sync_running)
    {
        ESP_LOGW(TAG, "WARNING: Sync is running! Deep sleep forced after sync.");
        s_pending_sleep_request = true;
        return;
    }
    ESP_LOGI(TAG, "Goodbye! Entering Deep Sleep now.");

    wifi_manager_stop();
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_deep_sleep_start();
}
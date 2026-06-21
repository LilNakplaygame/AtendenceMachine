#include "sync_service.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "nvs_flash.h"
#include "nvs.h"
#include <sys/time.h>

#include "time_sync.h"
#include "wifi_manager.h"

static const char *TAG = "Sync_Manager";

#define DAILY_TASK_STACK_SIZE 4096
#define NTP_SYNC_TIMEOUT_MS 20000 // Chờ tối đa 20s để SNTP báo lấy giờ thành công

static esp_timer_handle_t s_timer_handle = NULL;
static SemaphoreHandle_t s_sync_sem = NULL;

static volatile bool s_is_sync_running = false;
static volatile bool s_is_time_reliable = false;

// Enum phân loại lý do chạy Task
typedef enum
{
    REASON_BOOT = 0,
    REASON_RETRY,
    REASON_DAILY,
    REASON_WEB
} sync_reason_t;

/* --- HÀM XỬ LÝ NVS (BỘ NHỚ FLASH) --- */
static void save_time_to_nvs(time_t now)
{
    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READWRITE, &my_handle) == ESP_OK)
    {
        nvs_set_i64(my_handle, "last_time", (int64_t)now);
        nvs_commit(my_handle);
        nvs_close(my_handle);
        ESP_LOGI(TAG, "Saved current time to NVS.");
    }
}

static time_t load_time_from_nvs()
{
    nvs_handle_t my_handle;
    int64_t last_time = 0;
    if (nvs_open("storage", NVS_READONLY, &my_handle) == ESP_OK)
    {
        nvs_get_i64(my_handle, "last_time", &last_time);
        nvs_close(my_handle);
    }
    return (time_t)last_time;
}

/* --- CẦU NỐI VỚI CALLBACK TỪ time_sync.c --- */
void sync_service_mark_reliable(time_t current_time)
{
    s_is_time_reliable = true;
    save_time_to_nvs(current_time);
    ESP_LOGI(TAG, "Time is now RELIABLE (Callback triggered): %lld", (long long)current_time);

    if (s_sync_sem)
    {
        xSemaphoreGive(s_sync_sem);
    }
}

/* --- HÀM HẸN GIỜ (TIMER) --- */
static void schedule_next_sync(bool is_success)
{
    if (!s_timer_handle)
        return;
    esp_timer_stop(s_timer_handle);

    uint64_t delay_us = 0;
    static uint8_t retry_count = 0;

    if (is_success)
    {
        retry_count = 0;
        delay_us = 24ULL * 60 * 60 * 1000000ULL; // 24 tiếng lấy 1 lần
        ESP_LOGI(TAG, "Next sync scheduled in 24 hours.");
    }
    else
    {
        retry_count++;
        uint32_t wait_mins = (retry_count == 1) ? 1 : ((retry_count == 2) ? 2 : 5);
        delay_us = (uint64_t)wait_mins * 60 * 1000000ULL;
        ESP_LOGW(TAG, "Sync failed. Retry %d scheduled in %lu minutes.", retry_count, wait_mins);
    }
    esp_timer_start_once(s_timer_handle, delay_us);
}

static void sync_worker_task(void *arg)
{
    sync_reason_t reason = (sync_reason_t)arg;
    s_is_sync_running = true;

    ESP_LOGI(TAG, ">>> Start Time Sync (Reason: %d) <<<", reason);

    time_sync_init();

    bool sync_success = false;

    if (s_sync_sem != NULL)
    {
        xSemaphoreTake(s_sync_sem, 0);

        if (xSemaphoreTake(s_sync_sem, pdMS_TO_TICKS(NTP_SYNC_TIMEOUT_MS)) == pdTRUE)
        {
            sync_success = true;
        }
    }
    else
    {
        ESP_LOGE(TAG, "Loi: Semaphore chua duoc khoi tao!");
    }

    if (sync_success)
    {
        ESP_LOGI(TAG, "Task Sync finished successfully.");
    }
    else
    {
        s_is_time_reliable = false;
        ESP_LOGE(TAG, "Task Sync FAILED (Timeout). Time is UNRELIABLE.");
    }

    if (reason != REASON_WEB)
    {
        schedule_next_sync(sync_success);
    }

    s_is_sync_running = false;
    vTaskDelete(NULL);
}

static void timer_callback(void *arg)
{
    sync_reason_t reason = s_is_time_reliable ? REASON_DAILY : REASON_RETRY;
    xTaskCreate(sync_worker_task, "timer_sync", DAILY_TASK_STACK_SIZE, (void *)reason, 5, NULL);
}

esp_err_t sync_service_init(void)
{
    if (s_sync_sem == NULL)
    {
        s_sync_sem = xSemaphoreCreateBinary();
    }

    if (s_timer_handle)
        return ESP_OK;

    esp_timer_create_args_t timer_args = {
        .callback = timer_callback,
        .name = "sync_timer"};
    return esp_timer_create(&timer_args, &s_timer_handle);
}

esp_err_t sync_service_start(void)
{
    time_t last_time = load_time_from_nvs();
    if (last_time > 0)
    {
        struct timeval tv = {.tv_sec = last_time, .tv_usec = 0};
        settimeofday(&tv, NULL);
        ESP_LOGI(TAG, "Restored Safe Time from NVS: %lld", (long long)last_time);
    }

    s_is_time_reliable = false;

    xTaskCreate(sync_worker_task, "boot_sync", DAILY_TASK_STACK_SIZE, (void *)REASON_BOOT, 5, NULL);
    return ESP_OK;
}

esp_err_t sync_service_trigger_from_web(void)
{
    if (s_is_sync_running)
        return ESP_FAIL;

    s_is_sync_running = true;
    if (xTaskCreate(sync_worker_task, "web_sync", DAILY_TASK_STACK_SIZE, (void *)REASON_WEB, 5, NULL) != pdPASS)
    {
        s_is_sync_running = false;
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t sync_service_trigger_now(void)
{
    if (s_is_sync_running || s_is_time_reliable)
        return ESP_OK;

    s_is_sync_running = true;
    if (xTaskCreate(sync_worker_task, "wifi_trigger_sync", DAILY_TASK_STACK_SIZE, (void *)REASON_RETRY, 5, NULL) != pdPASS)
    {
        s_is_sync_running = false;
        return ESP_FAIL;
    }
    return ESP_OK;
}

bool sync_service_is_time_valid(void)
{
    return s_is_time_reliable;
}
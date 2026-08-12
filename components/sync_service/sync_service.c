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
#include "ds3231_driver.h"

static const char *TAG = "Sync_Manager";

#define DAILY_TASK_STACK_SIZE 4096
#define NTP_SYNC_TIMEOUT_MS 15000 // Chờ 15s để SNTP lấy giờ

static esp_timer_handle_t s_timer_handle = NULL;
static SemaphoreHandle_t s_sync_sem = NULL;

static volatile bool s_is_sync_running = false;
static volatile bool s_is_time_reliable = false;

typedef enum
{
    REASON_BOOT = 0,
    REASON_RETRY,
    REASON_DAILY,
    REASON_WEB
} sync_reason_t;

/* --- HÀM XỬ LÝ NVS (DỰ PHÒNG CẤP 2 NẾU RTC HỎNG PIN) --- */
static void save_time_to_nvs(time_t now)
{
    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READWRITE, &my_handle) == ESP_OK)
    {
        nvs_set_i64(my_handle, "last_time", (int64_t)now);
        nvs_commit(my_handle);
        nvs_close(my_handle);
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

/* --- CALLBACK KHI LẤY ĐƯỢC GIỜ TỪ INTERNET --- */
void sync_service_mark_reliable(time_t current_time)
{
    s_is_time_reliable = true;

    // 1. Lưu dự phòng vào NVS
    save_time_to_nvs(current_time);

    // 2. GHI ĐÈ GIỜ CHUẨN VÀO MODULE DS3231 ĐỂ CHỐNG SAI SỐ LÂU NGÀY
    struct tm timeinfo;
    localtime_r(&current_time, &timeinfo);
    if (ds3231_set_time(&timeinfo) == ESP_OK)
    {
        ESP_LOGI(TAG, "Đã lấy giờ Internet và hiệu chỉnh lại module DS3231!");
    }
    else
    {
        ESP_LOGE(TAG, "Lỗi: Không thể ghi giờ vào RTC DS3231!");
    }

    if (s_sync_sem)
    {
        xSemaphoreGive(s_sync_sem); // Báo tín hiệu cho Task biết là lấy giờ xong
    }
}

/* --- HÀM HẸN GIỜ (RETRY / DAILY) --- */
static void schedule_next_sync(bool is_success)
{
    if (!s_timer_handle)
        return;
    esp_timer_stop(s_timer_handle);

    uint64_t delay_us = 0;

    if (is_success)
    {
        delay_us = 12ULL * 60 * 60 * 1000000ULL; // Thành công thì 12 tiếng sau mới đồng bộ lại 1 lần
        ESP_LOGI(TAG, "Đồng bộ NTP thành công! Lần tiếp theo sau 12 tiếng.");
    }
    else
    {
        delay_us = 5ULL * 60 * 1000000ULL; // Thất bại thì cứ 5 phút thử lại 1 lần
        ESP_LOGW(TAG, "Đồng bộ NTP thất bại! Sẽ thử lại sau 5 phút.");
    }
    esp_timer_start_once(s_timer_handle, delay_us);
}

/* --- TASK LẤY GIỜ MẠNG (THÔNG MINH HƠN) --- */
static void sync_worker_task(void *arg)
{
    sync_reason_t reason = (sync_reason_t)arg;
    s_is_sync_running = true;
    bool sync_success = false;

    ESP_LOGI(TAG, ">>> Start NTP Network Sync (Reason: %d) <<<", reason);

    // BƯỚC 1: ĐỢI WI-FI KẾT NỐI (Tối đa chờ 10 giây nếu vừa Boot)
    int wait_wifi_count = 0;
    while (!wifi_manager_is_connected() && wait_wifi_count < 10)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
        wait_wifi_count++;
    }

    if (!wifi_manager_is_connected())
    {
        ESP_LOGW(TAG, "Không có Wi-Fi! Hủy lấy giờ NTP lần này.");
        goto end_task; // Bỏ qua, đi tới cuối hàm luôn
    }

    // BƯỚC 2: KHỞI ĐỘNG SNTP KHI ĐÃ CÓ WI-FI
    time_sync_init();

    // Dọn dẹp cờ Semaphore cũ (nếu có rác)
    if (s_sync_sem != NULL)
    {
        xSemaphoreTake(s_sync_sem, 0);

        // Chờ phản hồi từ time_sync.c
        if (xSemaphoreTake(s_sync_sem, pdMS_TO_TICKS(NTP_SYNC_TIMEOUT_MS)) == pdTRUE)
        {
            sync_success = true;
        }
    }

end_task:
    if (sync_success)
    {
        ESP_LOGI(TAG, "Đồng bộ giờ Internet XONG.");
    }
    else
    {
        // FIX BUG CỰC KỲ QUAN TRỌNG Ở ĐÂY:
        if (!s_is_time_reliable)
        {
            // Nếu ban đầu RTC hỏng, giờ mạng cũng Fail -> Mới thật sự mất giờ!
            ESP_LOGE(TAG, "NTP Timeout & RTC Error -> HỆ THỐNG KHÔNG CÓ GIỜ CHUẨN!");
        }
        else
        {
            // Nếu RTC ban đầu đã cho giờ chuẩn, mạng Fail -> Chẳng sao cả, vẫn xài giờ RTC
            ESP_LOGW(TAG, "Mất Internet, tiếp tục chạy bằng giờ của DS3231.");
        }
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
        s_sync_sem = xSemaphoreCreateBinary();
    if (s_timer_handle)
        return ESP_OK;
    esp_timer_create_args_t timer_args = {.callback = timer_callback, .name = "sync_timer"};
    return esp_timer_create(&timer_args, &s_timer_handle);
}

esp_err_t sync_service_start(void)
{
    s_is_time_reliable = false;
    setenv("TZ", "UTC-7", 1);
    tzset();

    struct tm rtc_time;
    // 1. KHỞI ĐỘNG ĐỌC GIỜ TỪ DS3231 TRƯỚC
    if (ds3231_get_time(&rtc_time) == ESP_OK)
    {
        if (rtc_time.tm_year >= (2024 - 1900))
        {
            time_t t = mktime(&rtc_time);
            struct timeval tv = {.tv_sec = t, .tv_usec = 0};
            settimeofday(&tv, NULL);

            s_is_time_reliable = true; // ĐÃ CÓ GIỜ CHUẨN TRONG TAY
            ESP_LOGI(TAG, "Đã khôi phục giờ từ DS3231: %02d/%02d/%04d %02d:%02d:%02d",
                     rtc_time.tm_mday, rtc_time.tm_mon + 1, rtc_time.tm_year + 1900,
                     rtc_time.tm_hour, rtc_time.tm_min, rtc_time.tm_sec);
        }
    }
    else
    {
        ESP_LOGE(TAG, "Lỗi I2C hoặc hết pin DS3231! Khôi phục tạm từ bộ nhớ Flash NVS.");
        time_t last_time = load_time_from_nvs();
        if (last_time > 0)
        {
            struct timeval tv = {.tv_sec = last_time, .tv_usec = 0};
            settimeofday(&tv, NULL);
        }
    }

    // 2. KÍCH HOẠT TASK KẾT NỐI MẠNG ĐỂ LẤY GIỜ SIÊU CHÍNH XÁC (Hiệu chỉnh lại RTC)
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
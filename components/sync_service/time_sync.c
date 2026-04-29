#include "time_sync.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include <time.h>
#include <sys/time.h>
#include "sync_service.h"

static const char *TAG = "Time_Sync";

void time_sync_notification_cb(struct timeval *tv)
{
    ESP_LOGI("Time_Sync", "SNTP Auto-Sync Completed! Kích hoạt cập nhật hệ thống.");

    // Báo cho sync_service biết là giờ đã chuẩn để nó lưu NVS và bật cờ
    sync_service_mark_reliable(tv->tv_sec);
}

void time_sync_init(void)
{
    ESP_LOGI(TAG, "Initializing SNTP...");
    setenv("TZ", "CST-7", 1);
    tzset();

    if (esp_sntp_enabled())
    {
        return;
    }

    // 2. Đăng ký hàm callback ở trên
    sntp_set_time_sync_notification_cb(time_sync_notification_cb);

    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    esp_sntp_setservername(2, "time.windows.com");
    esp_sntp_init();
}
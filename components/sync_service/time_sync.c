#include "time_sync.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include <string.h>
static const char *TAG = "Time_Sync";
/* --- CONFIGURATION --- */
#define NTP_SERVER_1 "time.google.com"
#define NTP_SERVER_2 "time.cloudflare.com"
#define NTP_SERVER_3 "pool.ntp.org"
#define MY_TIMEZONE "ICT-7"              // UTC+7
#define TIME_VALID_MIN 1609459200        // 01/01/2021 (Tránh ngày mặc định 1970)
#define MAX_RELIABLE_SEC (3 * 24 * 3600) // 3 ngày không sync thì coi là cũ

/* --- INTERNAL DATA --- */
// Biến lưu trong RTC Memory (Sống qua Deep Sleep)
RTC_DATA_ATTR static time_t s_rtc_last_ntp_ts = 0;

static EventGroupHandle_t s_time_event_group = NULL;
#define TIME_SYNC_BIT BIT0

/* --- CALLBACKS --- */

static void sntp_sync_cb(struct timeval *tv)
{
    time_t now = tv->tv_sec;
    s_rtc_last_ntp_ts = now; // Cập nhật RTC RAM ngay

    ESP_LOGI(TAG, "NTP Synced! Timestamp: %lld", (long long)now);

    if (s_time_event_group)
    {
        // Set bit để báo hiệu xong. Không cần log chi tiết ở đây để tránh nhiễu ISR (nếu có)
        xEventGroupSetBits(s_time_event_group, TIME_SYNC_BIT);
    }
}

/* --- PUBLIC API --- */

void time_sync_init(void)
{
    if (s_time_event_group == NULL)
    {
        s_time_event_group = xEventGroupCreate();
    }

    // Nếu đã chạy rồi thì không init lại
    if (esp_sntp_enabled())
    {
        ESP_LOGD(TAG, "SNTP already running");
        return;
    }

    ESP_LOGI(TAG, "Initializing SNTP...");

    // Cấu hình Timezone
    setenv("TZ", MY_TIMEZONE, 1);
    tzset();

    // Cấu hình SNTP
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);

    // Config Server (Standard ESP-IDF way)
    esp_sntp_setservername(0, NTP_SERVER_1);
    esp_sntp_setservername(1, NTP_SERVER_2);
    esp_sntp_setservername(2, NTP_SERVER_3);

    // Set callback update immediate
    esp_sntp_set_time_sync_notification_cb(sntp_sync_cb);
    esp_sntp_set_sync_mode(SNTP_SYNC_MODE_IMMED);

    esp_sntp_init();
}

esp_err_t time_sync_wait(uint32_t timeout_ms)
{
    // 1. Kiểm tra nhanh nếu thư viện báo đã xong
    if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED)
    {
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Waiting for system time...");

    // 2. Chờ Event Group
    EventBits_t bits = xEventGroupWaitBits(
        s_time_event_group,
        TIME_SYNC_BIT,
        pdFALSE, // QUAN TRỌNG: pdFALSE = KHÔNG xoá bit sau khi đọc (để task khác đọc được)
        pdFALSE, // Wait for all bits (không quan trọng vì chỉ có 1 bit)
        pdMS_TO_TICKS(timeout_ms));

    if (bits & TIME_SYNC_BIT)
    {
        // In thời gian ra để debug
        time_t now;
        struct tm timeinfo;
        time(&now);
        localtime_r(&now, &timeinfo);
        ESP_LOGI(TAG, "Current time: %02d:%02d:%02d %02d/%02d/%04d",
                 timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec,
                 timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900);
        return ESP_OK;
    }

    ESP_LOGW(TAG, "Time sync timeout!");
    return ESP_ERR_TIMEOUT;
}

/* --- HELPER FUNCTION CHO DEBUG --- */
// static const char *sntp_get_status_string(sntp_sync_status_t status)
// {
//     switch (status)
//     {
//     case SNTP_SYNC_STATUS_RESET:
//         return "RESET (Chưa chạy/Mất kết nối)";
//     case SNTP_SYNC_STATUS_COMPLETED:
//         return "COMPLETED (Đã xong)";
//     case SNTP_SYNC_STATUS_IN_PROGRESS:
//         return "IN_PROGRESS (Đang gửi request...)";
//     default:
//         return "UNKNOWN";
//     }
// }

// /* --- MODIFIED WAIT FUNCTION --- */
// esp_err_t time_sync_wait(uint32_t timeout_ms)
// {
//     ESP_LOGI(TAG, "Waiting for system time... Timeout: %d ms", (int)timeout_ms);

//     uint32_t elapsed = 0;
//     const uint32_t step_ms = 1000; // Kiểm tra mỗi 1 giây

//     while (elapsed < timeout_ms)
//     {
//         // 1. Check trạng thái SNTP hiện tại
//         sntp_sync_status_t status = sntp_get_sync_status();
//         ESP_LOGI(TAG, "[%d/%d ms] SNTP Status: %s", (int)elapsed, (int)timeout_ms, sntp_get_status_string(status));

//         // 2. Check Event Group (Xem callback đã được gọi chưa)
//         EventBits_t bits = xEventGroupGetBits(s_time_event_group);
//         if (bits & TIME_SYNC_BIT)
//         {
//             // Nếu bit đã set -> Thành công
//             time_t now;
//             struct tm timeinfo;
//             time(&now);
//             localtime_r(&now, &timeinfo);
//             ESP_LOGI(TAG, "SUCCESS! Current time: %02d:%02d:%02d %02d/%02d/%04d",
//                      timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec,
//                      timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900);
//             return ESP_OK;
//         }

//         // 3. Nếu đang ở trạng thái RESET quá lâu -> Cảnh báo
//         if (status == SNTP_SYNC_STATUS_RESET && elapsed > 5000)
//         {
//             ESP_LOGW(TAG, "Warning: SNTP vẫn ở trạng thái RESET. Kiểm tra lại kết nối Wi-Fi!");
//         }

//         vTaskDelay(pdMS_TO_TICKS(step_ms));
//         elapsed += step_ms;
//     }

//     ESP_LOGE(TAG, "Time sync TIMEOUT! Không thể lấy thời gian.");
//     return ESP_ERR_TIMEOUT;
// }

bool time_sync_is_valid(void)
{
    if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED)
        return true;

    time_t now;
    time(&now);
    return (now > TIME_VALID_MIN);
}

bool time_sync_needs_update(void)
{
    time_t now;
    time(&now);

    ESP_LOGD(TAG, "Check Sync Logic: Now=%lld, Last=%lld", (long long)now, (long long)s_rtc_last_ntp_ts);

    // 1. Mất điện (RTC reset)
    if (s_rtc_last_ntp_ts == 0)
    {
        ESP_LOGW(TAG, "Force Sync: First boot / Power loss");
        return true;
    }

    // 2. Thời gian hệ thống sai (về năm 1970)
    if (now < TIME_VALID_MIN)
    {
        ESP_LOGW(TAG, "Force Sync: System time invalid");
        return true;
    }

    // 3. Thời gian hiện tại nhỏ hơn lần sync cuối (Vô lý -> Có thể pin CMOS/RTC lỗi)
    if (now < s_rtc_last_ntp_ts)
    {
        ESP_LOGW(TAG, "Force Sync: Time backward jump detected");
        return true;
    }

    // 4. Đã quá lâu chưa có mạng (Drift time)
    if ((now - s_rtc_last_ntp_ts) > MAX_RELIABLE_SEC)
    {
        ESP_LOGW(TAG, "Force Sync: Data expired (>3 days)");
        return true;
    }

    ESP_LOGI(TAG, "Time is valid. No immediate sync needed.");
    return false;
}

time_t time_sync_get_last_ntp_ts(void)
{
    return s_rtc_last_ntp_ts;
}
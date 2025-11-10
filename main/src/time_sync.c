#include "time_sync.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <time.h>

static const char *TAG = "TIME_SYNC";

#define TIME_VALID_THRESHOLD 1000000000  // ~2001-09-09, dưới là coi như "rác"
#define TIME_MAX_AGE_SEC (3 * 24 * 3600) // optional: 3 ngày, tuỳ m dùng hay k

// Biến trạng thái trong RAM
static bool s_time_synced = false;

// Biến giữ lần NTP gần nhất trong RTC (sống qua deep sleep, mất khi mất nguồn thật)
RTC_DATA_ATTR static time_t s_rtc_last_ntp_ts = 0;

void time_sync_init(void)
{
    setenv("TZ", "ICT-7", 1);
    tzset();
}

static void sntp_sync_time_cb(struct timeval *tv)
{
    s_time_synced = true;

    time_t now = tv->tv_sec;
    s_rtc_last_ntp_ts = now; // 🔹 Lưu lại vào RTC

    char buf[64];
    struct tm timeinfo;
    localtime_r(&now, &timeinfo);
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &timeinfo);
    ESP_LOGI(TAG, "SNTP sync success, current time: %s", buf);
}

/*----------------------------------------------------
 * Hàm NTP blocking
 *----------------------------------------------------*/
// Chỉ NTP nếu giờ đang rác / chưa hợp lệ
esp_err_t time_sync_invalid(uint32_t timeout_ms)
{
    time_t now;
    time(&now);

    if (now > TIME_VALID_THRESHOLD)
    {
        ESP_LOGI(TAG, "Time already looks valid, skip NTP");
        s_time_synced = true;
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Starting SNTP sync (invalid time)...");

    if (esp_sntp_enabled())
    {
        esp_sntp_stop();
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    sntp_setoperatingmode(SNTP_OPMODE_POLL);
    sntp_setservername(0, "pool.ntp.org");
    sntp_setservername(1, "time.google.com");
    sntp_set_time_sync_notification_cb(sntp_sync_time_cb);
    sntp_init();

    uint32_t waited = 0;
    const uint32_t step = 500;

    while (waited < timeout_ms)
    {
        vTaskDelay(pdMS_TO_TICKS(step));
        waited += step;

        time(&now);
        if (now > TIME_VALID_THRESHOLD)
        {
            s_time_synced = true;
            s_rtc_last_ntp_ts = now;
            ESP_LOGI(TAG, "Time sync done (invalid→valid)");
            return ESP_OK;
        }
    }

    ESP_LOGW(TAG, "Time sync timeout after %u ms", (unsigned)timeout_ms);
    return ESP_ERR_TIMEOUT;
}

// Luôn cố gắng NTP, kể cả giờ đang "có vẻ hợp lý"
esp_err_t time_sync_blocking(uint32_t timeout_ms)
{
    time_t now;
    time(&now);

    ESP_LOGI(TAG, "Starting SNTP sync (force)...");

    if (esp_sntp_enabled())
    {
        esp_sntp_stop();
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    sntp_setoperatingmode(SNTP_OPMODE_POLL);
    sntp_setservername(0, "pool.ntp.org");
    sntp_setservername(1, "time.google.com");
    sntp_set_time_sync_notification_cb(sntp_sync_time_cb);
    sntp_init();

    uint32_t waited = 0;
    const uint32_t step = 500;

    while (waited < timeout_ms)
    {
        vTaskDelay(pdMS_TO_TICKS(step));
        waited += step;

        time(&now);
        if (now > TIME_VALID_THRESHOLD)
        {
            s_time_synced = true;
            s_rtc_last_ntp_ts = now;
            ESP_LOGI(TAG, "Time sync done (force)");
            return ESP_OK;
        }
    }

    ESP_LOGW(TAG, "Time sync (force) timeout after %u ms", (unsigned)timeout_ms);
    return ESP_ERR_TIMEOUT;
}

/*----------------------------------------------------
 * Check đã sync trong phiên boot này chưa
 *----------------------------------------------------*/
bool time_sync_is_synced(void)
{
    if (s_time_synced)
        return true;

    time_t now;
    time(&now);
    if (now > TIME_VALID_THRESHOLD)
    {
        s_time_synced = true;
        return true;
    }
    return false;
}

/*----------------------------------------------------
 * Lấy timestamp lần NTP gần nhất (RTC)
 *----------------------------------------------------*/
time_t time_sync_get_last_ntp_ts(void)
{
    return s_rtc_last_ntp_ts; // 0 = chưa từng NTP hoặc mất nguồn
}

/*----------------------------------------------------
 * Quyết định: lúc boot có cần bắt buộc NTP không?
 *----------------------------------------------------*/
bool time_sync_need_boot_sync(void)
{
    time_t now;
    time(&now);

    // 1) Nếu RTC chưa từng lưu NTP -> flash mới / mất nguồn thật
    if (s_rtc_last_ntp_ts == 0)
    {
        ESP_LOGW(TAG, "last_ntp_ts == 0 -> first boot or power loss -> need NTP");
        return true;
    }

    // 2) Nếu giờ hiện tại trông vẫn "rác"
    if (now < TIME_VALID_THRESHOLD)
    {
        ESP_LOGW(TAG, "Current time invalid (< threshold) -> need NTP");
        return true;
    }

    // 3) Nếu giờ chạy ngược (now < last_ntp) -> có gì đó sai sai
    if (now < s_rtc_last_ntp_ts)
    {
        ESP_LOGW(TAG, "Current time < last_ntp_ts -> time jumped backwards -> need NTP");
        return true;
    }

    // 4) Optional: nếu quá lâu không NTP lại (vd > 3 ngày) -> cưỡng ép sync
    if ((now - s_rtc_last_ntp_ts) > TIME_MAX_AGE_SEC)
    {
        ESP_LOGI(TAG, "Last NTP too old (> %d sec), recommend NTP again", TIME_MAX_AGE_SEC);
        return true;
    }

    // Nếu qua hết các check trên -> giờ coi như ok, không cần NTP bắt buộc khi boot
    ESP_LOGI(TAG, "Boot time looks OK (last_ntp_ts=%ld), no need forced NTP", (long)s_rtc_last_ntp_ts);
    return false;
}

#ifndef TIME_SYNC__H
#define TIME_SYNC__H

#include "esp_err.h"
#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Khởi tạo SNTP, set Timezone.
     */
    void time_sync_init(void);

    /**
     * @brief Chờ đồng bộ thời gian (Blocking).
     * @param timeout_ms Thời gian chờ tối đa (ms).
     * @return ESP_OK nếu đã có thời gian chuẩn.
     */
    esp_err_t time_sync_wait(uint32_t timeout_ms);

    /**
     * @brief Kiểm tra xem thời gian hệ thống đã chuẩn chưa.
     */
    bool time_sync_is_valid(void);

    /**
     * @brief Logic thông minh: Kiểm tra xem có CẦN thiết phải bật WiFi để sync lại không.
     * Dựa trên RTC memory lưu timestamp lần sync cuối.
     * @return true: Cần sync ngay (Wifi on). false: Thời gian vẫn tin cậy (Wifi off).
     */
    bool time_sync_needs_update(void);

    /**
     * @brief Lấy timestamp của lần sync NTP thành công cuối cùng.
     */
    time_t time_sync_get_last_ntp_ts(void);

#ifdef __cplusplus
}
#endif

#endif // TIME_SYNC__H
#ifndef SYNC_SERVICE_H
#define SYNC_SERVICE_H

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

// Cấu hình giờ mặc định (23:00)
#define SYNC_SERVICE_DEFAULT_HOUR 20
#define SYNC_SERVICE_DEFAULT_MINUTE 10

    /**
     * @brief Khởi tạo Service.
     */
    esp_err_t sync_service_init(void);

    /**
     * @brief Bắt đầu Service. Tự động kiểm tra tính toàn vẹn của thời gian.
     */
    esp_err_t sync_service_start(void);

    /**
     * @brief Dừng Service (Dừng Timer).
     */
    esp_err_t sync_service_stop(void);

    /**
     * @brief Kích hoạt Full Sync (Data + Time) ngay lập tức.
     */
    esp_err_t sync_service_trigger_now(void);

    esp_err_t sync_service_trigger_from_web(void);

    esp_err_t sync_service_set_schedule(uint8_t hour, uint8_t minute);

    /**
     * @brief Kiểm tra xem giờ hệ thống có tin cậy để ghi log không.
     */
    bool sync_service_is_time_valid(void);

    /**
     * @brief Vào chế độ Deep Sleep.
     * @note  Cần cấu hình nguồn đánh thức (nút nhấn/timer) trước hoặc trong hàm này.
     */
    void sync_service_enter_deep_sleep(void);

    esp_err_t sync_service_trigger_push(void);

#ifdef __cplusplus
}
#endif

#endif // SYNC_SERVICE_H
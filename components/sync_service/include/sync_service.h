#ifndef SYNC_SERVICE_H
#define SYNC_SERVICE_H

#include "esp_err.h"
#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Khởi tạo các Timer dùng cho dịch vụ Sync
     */
    esp_err_t sync_service_init(void);

    /**
     * @brief Bắt đầu luồng kiểm tra giờ (Load NVS và gọi NTP lần đầu)
     */
    esp_err_t sync_service_start(void);

    void sync_service_mark_reliable(time_t current_time);

    /**
     * @brief Kích hoạt đồng bộ thủ công từ Web Admin
     */
    esp_err_t sync_service_trigger_from_web(void);

    /**
     * @brief Kiểm tra xem giờ hiện tại có chuẩn xác không
     * @return true nếu đã lấy giờ mạng thành công, false nếu đang dùng giờ NVS/sai giờ
     */
    bool sync_service_is_time_valid(void);

#ifdef __cplusplus
}
#endif

#endif // SYNC_SERVICE_H
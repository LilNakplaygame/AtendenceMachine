#ifndef TIME_SYNC_H
#define TIME_SYNC_H

#include "esp_err.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Khởi tạo dịch vụ SNTP và cấu hình Múi giờ
     */
    void time_sync_init(void);

    /**
     * @brief Chờ cho đến khi lấy được giờ từ Internet
     * @param timeout_ms Thời gian chờ tối đa (ms)
     * @return ESP_OK nếu thành công, ESP_FAIL nếu quá hạn
     */
    esp_err_t time_sync_wait(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif // TIME_SYNC_H
#ifndef WEB_PORTAL_H
#define WEB_PORTAL_H

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Khởi tạo các tài nguyên cho Web Portal (Timer).
     * @note Hàm này nên được gọi một lần trong app_main().
     * @return ESP_OK nếu thành công.
     */
    esp_err_t web_portal_init(void);

    /**
     * @brief Mở Web Portal.
     * * Quy trình:
     * 1. Bật WiFi (Start Wifi Manager).
     * 2. Chờ kết nối WiFi (hoặc timeout).
     * 3. Khởi động HTTP Server.
     * 4. Bắt đầu đếm ngược thời gian tự động tắt (Kick timer).
     * * @return ESP_OK nếu mở thành công.
     */
    esp_err_t web_portal_open(void);

    /**
     * @brief Đóng Web Portal ngay lập tức.
     * * Quy trình:
     * 1. Dừng Timer.
     * 2. Tắt HTTP Server.
     * 3. Tắt WiFi (để tiết kiệm điện).
     * * @return ESP_OK nếu đóng thành công hoặc ESP_ERR_INVALID_STATE nếu chưa mở.
     */
    esp_err_t web_portal_close(void);

    /**
     * @brief Gia hạn thời gian hoạt động của Portal.
     * * Hàm này thường được gọi bên trong các HTTP Request Handler.
     * Mỗi khi có người dùng thao tác trên Web, timer sẽ được reset lại từ đầu (ví dụ: 5 phút).
     */
    void web_portal_kick(void);

    /**
     * @brief Kiểm tra xem Portal có đang mở hay không.
     * @return true nếu đang mở, false nếu đang đóng.
     */
    bool web_portal_is_open(void);

#ifdef __cplusplus
}
#endif

#endif // WEB_PORTAL_H
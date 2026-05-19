#ifndef WEB_AUTH_H
#define WEB_AUTH_H

#include "esp_err.h"
#include "esp_http_server.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

// Cấu hình mặc định
#define WEB_AUTH_USERNAME "ceec"
#define WEB_AUTH_DEFAULT_PASS "1234"
#define WEB_AUTH_MAX_PASS_LEN 32

    /**
     * @brief Khởi tạo module Auth, load password từ NVS
     */
    esp_err_t web_auth_init(void);

    /**
     * @brief Kiểm tra Basic Auth từ request
     * @return true nếu hợp lệ, false nếu sai (tự động gửi response 401)
     */
    bool web_auth_check(httpd_req_t *req);

    /**
     * @brief Đổi mật khẩu
     * @return ESP_OK nếu thành công
     */
    esp_err_t web_auth_change_password(const char *old_pass, const char *new_pass);

    const char *web_auth_get_password(void);

#ifdef __cplusplus
}
#endif

#endif
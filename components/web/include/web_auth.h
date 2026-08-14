#ifndef WEB_AUTH_H
#define WEB_AUTH_H

#include "esp_err.h"
#include "esp_http_server.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

// Cấu hình mặc định (MẬT KHẨU GỐC)
#define WEB_AUTH_USERNAME "ceec"
#define WEB_AUTH_DEFAULT_PASS "1234"
#define WEB_AUTH_MAX_PASS_LEN 32

    esp_err_t web_auth_init(void);
    bool web_auth_check(httpd_req_t *req);

    esp_err_t web_auth_change_password(const char *old_pass, const char *new_pass);

    const char *web_auth_get_password(void);
    esp_err_t web_auth_handle_login(httpd_req_t *req, const char *input_pass);
    esp_err_t web_auth_reset_password(void);

#ifdef __cplusplus
}
#endif

#endif
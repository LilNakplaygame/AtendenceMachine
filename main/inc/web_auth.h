#ifndef WEB_AUTH_H
#define WEB_AUTH_H

#include "esp_err.h"
#include "esp_http_server.h"

#define WEB_AUTH_USERNAME "admin"

#define WEB_AUTH_MAX_PASS_LEN 32

#define WEB_AUTH_DEFAULT_PASS "1234"

esp_err_t web_auth_init(void);

bool web_auth_check(httpd_req_t *req);

esp_err_t web_auth_change_password(const char *old_pass, const char *new_pass);

#endif

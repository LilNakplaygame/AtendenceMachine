#ifndef WEB_PORTAL_H
#define WEB_PORTAL_H

#include <stdbool.h>
#include "esp_err.h"

esp_err_t web_portal_init(void);

// Mở portal: đảm bảo có WiFi, start web server, bật timer auto-off
esp_err_t web_portal_open(void);

// Đóng portal: stop web server + tắt WiFi + dừng timer
esp_err_t web_portal_close(void);

// Cho HTTP server gọi mỗi lần có request → gia hạn timeout
void web_portal_kick(void);

// Kiểm tra portal đang mở hay không
bool web_portal_is_open(void);

#endif

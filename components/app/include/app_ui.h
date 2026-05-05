#ifndef APP_UI_H
#define APP_UI_H

#include <stdint.h>
#include <stdbool.h>
#include "bsp_data_spi_bus.h" // Chứa định nghĩa IMAGE và GIF_name

void app_ui_init(void);

// Hàm vẽ giao diện bằng code (Ngày thường)
void app_screen_show_normal(IMAGE status, const char *user_name, const char *user_id, const char *msg);

// Hàm hiển thị GIF sự kiện (Ngày lễ)
void app_screen_show_event(IMAGE status, GIF_name gif_name, const char *user_name, const char *user_id, const char *msg);

#endif // APP_UI_H
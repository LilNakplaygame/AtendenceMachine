#ifndef APP_SENSORS_H
#define APP_SENSORS_H

#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

// Gọi file chứa định nghĩa struct attendance_event_t của bạn vào đây
// (Tôi giả sử nó nằm trong app_defs.h)
#include "app_defs.h"

// Khởi tạo các cảm biến và đưa cho nó cái Hộp thư của Hệ thống
void app_sensors_init(QueueHandle_t main_attendance_queue);

// Các API cho chế độ Đăng ký (Enroll)
esp_err_t app_sensors_wait_for_card(char *out_uid, size_t max_len);
esp_err_t app_sensors_wait_for_finger(uint16_t *out_id);
void app_sensors_rollback_finger(uint16_t fid);

#endif // APP_SENSORS_H
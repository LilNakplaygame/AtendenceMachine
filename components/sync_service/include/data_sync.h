#ifndef DATA_SYNC_H
#define DATA_SYNC_H

#include "esp_err.h"

/**
 * @brief Thực hiện quy trình đọc log -> đóng gói JSON -> Gửi HTTP -> Xóa log.
 * Hàm này sẽ BLOCKING (chạy lâu), nên cần được gọi trong một Task.
 * * @return ESP_OK nếu toàn bộ quy trình thành công.
 */
esp_err_t data_sync_execute_process(void);

#endif
#ifndef DATA_SYNC_H
#define DATA_SYNC_H

#include "esp_err.h"
#include "Sheet.h"

/**
 * @brief Thực hiện quy trình đọc log -> đóng gói JSON -> Gửi HTTP -> Xóa log.
 * Hàm này sẽ BLOCKING (chạy lâu), nên cần được gọi trong một Task.
 * * @return ESP_OK nếu toàn bộ quy trình thành công.
 */
esp_err_t data_sync_execute_process(void);

// /**
//  * @brief Thực hiện truyền post từng người điểm danh lên server. Nếu thất bại thì mới lưu vào SDcard.
//  * @param[in] object Con trỏ tới đối tượng cần post.
//  * @return:
//  * - ESP_OK nếu post thành công.
//  * - ESP_FAIL nếu post thất bại. Lúc này lưu vào SDcard.
//  */
// esp_err_t data_sync_current_log(Log_Sheet_Object_t *object);

#endif
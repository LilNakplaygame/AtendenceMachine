#pragma once
#include <stdint.h>
#include <time.h>
#include <stdbool.h>
#include "esp_err.h"
#include "esp_http_server.h"
#include "SDcard.h"
#include "app_defs.h"

#define DELETE_ACTION -1
#define UPDATE_ACTION 0
#define ENROLL_ACTION 1

esp_err_t Sheet_Init_Folders(void);
/**
 * @brief Đăng ký người dùng mới.
 * @param[in] user Địa chỉ con trỏ đến đối tượng người dùng cần thêm.
 * @return
 * - ESP_OK nếu thành công.
 * - ESP_FAIL nếu không mở được file.
 */
esp_err_t Sheet_Enroll(User_Sheet_Object_t *user);

/**
 * @brief Xóa người dùng khỏi hệ thống.
 * @param[in] user Địa chỉ con trỏ đến đối tượng người dùng cần xóa.
 * @return
 * - ESP_OK nếu thành công.
 * - ESP_FAIL nếu không mở được file.
 */
esp_err_t Sheet_Delete(User_Sheet_Object_t *user);

/**
 * @brief Tìm kiếm người dùng trong danh sách đã đăng ký.
 * @param[in, out] user Địa chỉ con trỏ người dùng cần tìm (chứa ID vân tay hoặc mã thẻ). Trả ra toàn bộ thông tin nếu tìm thấy.
 * @return
 * - ESP_OK nếu tìm thấy.
 * - ESP_ERR_NOT_FOUND nếu không tìm thấy ai khớp dữ liệu.
 * - ESP_FAIL nếu gặp lỗi đọc thẻ SD.
 */
esp_err_t Sheet_Search(User_Sheet_Object_t *user);

/**
 * @brief Cập nhật lại thông tin người dùng.
 * Tìm theo User ID (mã định danh) và sửa thông tin theo bản ghi mới.
 * @param[in] user Thông tin người dùng cần cập nhật.
 * @return ESP_OK nếu thực hiện thành công.
 */
esp_err_t Sheet_Update(User_Sheet_Object_t *user);

esp_err_t Sheet_LogCSV_Dynamic(const char *file_path, const char *time_str, const User_Sheet_Object_t *user);

esp_err_t Sheet_LogUnsynced(const log_msg_t *log_entry);

void Sheet_ClearUnsynced();

esp_err_t Sheet_List_GetChunk(uint32_t start_index, uint16_t request_count, User_Sheet_Object_t *out_users, uint16_t *out_actual_count);

esp_err_t Sheet_StreamFileToHTTP(httpd_req_t *req, const char *filename);

esp_err_t Sheet_ViewLogAsJSON(httpd_req_t *req, const char *filename);

esp_err_t Sheet_GetLogFileList(char *json_buf, size_t max_len);

esp_err_t Sheet_DeleteLogFile(const char* filename);

esp_err_t Sheet_DeleteAllUsers(void);
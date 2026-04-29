#pragma once
#include <stdint.h>
#include <time.h>
#include <stdbool.h>
#include "esp_err.h"
#include "SDcard.h"

#define DELETE_ACTION -1
#define UPDATE_ACTION 0
#define ENROLL_ACTION 1

typedef struct __attribute__((packed))
{
    int64_t birthday;
    uint16_t finger_uid;
    bool is_male;

    char user_id[16];
    char card_uid[16];
    char department[16];
    char name[64];

} User_Sheet_Object_t;

typedef struct
{
    User_Sheet_Object_t user_data;
    char time_str[32];
} log_msg_t;

typedef struct __attribute__((packed))
{
    int64_t timestamp;
    User_Sheet_Object_t user_data;
} Log_Sheet_Object_t;

typedef struct __attribute__((packed))
{
    int8_t action_type;
    User_Sheet_Object_t user_data;
} Action_Log_Object_t;

extern const size_t STU_SIZE;
extern const size_t LOG_SIZE;
extern const size_t ACT_SIZE;

esp_err_t Sheet_ClearAll();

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

esp_err_t Sheet_LogCSV(const log_msg_t *log_entry);

esp_err_t Sheet_List_GetChunk(uint32_t start_index, uint16_t request_count, User_Sheet_Object_t *out_users, uint16_t *out_actual_count);

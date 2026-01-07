#ifndef APP_H
#define APP_H

#include "esp_err.h"
#include "app_defs.h"
#include <stdint.h>

// --- Data Structures ---

// Thông tin người dùng (Dùng chung cho Register và Update)
typedef struct
{
    char student_id[32]; // ID định danh chính
    char name[64];       // Họ tên
    char class[32];      // Lớp/Phòng ban
} app_user_t;

// Kết quả trả về sau khi đăng ký
typedef struct
{
    uint16_t finger_id; // ID vân tay (nếu có)
    char card_uid[24];  // UID thẻ (nếu có)
} app_res_t;

// --- Public API ---

/**
 * @brief Khởi động toàn bộ ứng dụng (Wifi, Sensor, Web, Sync...)
 */
esp_err_t app_init(void);

/**
 * @brief Quy trình đăng ký người dùng mới (Vân tay -> Thẻ -> Server)
 * @param info Thông tin người dùng
 * @param out_res Kết quả trả về
 */
esp_err_t app_user_enroll(const app_user_t *info, app_res_t *out_res);

/**
 * @brief Xóa người dùng (Xóa vân tay máy + Gọi Server xóa DB)
 */
esp_err_t app_user_delete(const char *mssv, int finger_id);

/**
 * @brief Cập nhật thông tin người dùng lên Server
 */
esp_err_t app_user_update(const app_user_t *info);

/**
 * @brief Lấy danh sách user (JSON) từ Server để hiển thị Web
 */
esp_err_t app_user_list(char *buffer, size_t max_len);

#endif // APP_H
#ifndef APP_H
#define APP_H

#include "esp_err.h"
#include <stddef.h>
#include "app_defs.h"
#include "Sheet.h" // Chứa định nghĩa User_Sheet_Object_t và attendance_event_t

// ==========================================
// 1. KHỞI TẠO HỆ THỐNG CORE
// ==========================================
esp_err_t app_init(void);

// ==========================================
// 2. QUẢN LÝ DATABASE USER (CRUD)
// ==========================================
esp_err_t app_user_enroll(const char *student_id, const char *enroll_type);
esp_err_t app_user_edit(User_Sheet_Object_t *updated_user);
esp_err_t app_user_delete(const char *user_id_to_delete);

// ==========================================
// 3. API CHO WEB SERVER GIAO TIẾP
// ==========================================
void app_trigger_enroll_async(const char *id, const char *type);
int app_get_enroll_status(char *out_msg, size_t max_len);
void app_reset_enroll_status(void);

#endif // APP_H
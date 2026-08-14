#ifndef APP_H
#define APP_H

#include "esp_err.h"
#include <stddef.h>
#include "app_defs.h"
#include "Sheet.h"

typedef enum
{
    SYS_STATE_BOOTING,
    SYS_STATE_IDLE,
    SYS_STATE_ENROLLING,
    SYS_STATE_WEB_ADMIN,
    SYS_STATE_SAFE_MODE,
    SYS_STATE_LOW_BATTERY
} app_state_t;

esp_err_t app_init(void);

app_state_t app_get_state(void);
bool app_set_state(app_state_t new_state);

esp_err_t app_user_enroll(const char *student_id, const char *enroll_type);
esp_err_t app_user_edit(User_Sheet_Object_t *updated_user, bool clear_finger, bool clear_card);
esp_err_t app_user_delete(const char *user_id_to_delete);
void app_trigger_enroll_async(const char *id, const char *type);
int app_get_enroll_status(char *out_msg, size_t max_len);
void app_reset_enroll_status(void);

#endif
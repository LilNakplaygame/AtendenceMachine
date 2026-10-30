#ifndef APP_H
#define APP_H

#include "esp_err.h"
#include <stddef.h>
#include "app_defs.h"
#include "Sheet.h"
#include "esp_http_server.h"

typedef enum
{
    SYS_STATE_BOOTING,
    SYS_STATE_IDLE,
    SYS_STATE_ENROLLING,
    SYS_STATE_WEB_ADMIN,
    SYS_STATE_SAFE_MODE,
    SYS_STATE_LOW_BATTERY,
    SYS_STATE_RESTORING,
    SYS_STATE_BACKUP
} app_state_t;

esp_err_t app_init(void);

app_state_t app_get_state(void);

bool app_set_state(app_state_t new_state);

esp_err_t app_user_enroll(const char *student_id, const char *enroll_type);

esp_err_t app_user_edit(User_Sheet_Object_t *updated_user, bool clear_f1, bool clear_f2, bool clear_card);

esp_err_t app_user_delete(const char *user_id_to_delete);

esp_err_t app_user_delete_all(void);

void app_trigger_enroll_async(const char *id, const char *type);

int app_get_enroll_status(char *out_msg, size_t max_len);

void app_reset_enroll_status(void);

esp_err_t app_backup_export_stream(httpd_req_t *req);

esp_err_t app_trigger_restore(void);

void app_get_restore_status(int *status, int *progress);

int app_get_battery_mv(void);

bool app_is_charging(void);

#endif
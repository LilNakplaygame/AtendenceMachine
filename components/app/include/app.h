#ifndef APP_H
#define APP_H

#include "esp_err.h"
#include "app_defs.h"
#include <stdint.h>

#include <string.h>
#include "TFT.h"
#include "W25Q.h"
#include "SDcard.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_task_wdt.h"
#include "esp_log.h"
#include "time.h"
#include "rom/ets_sys.h"
#include "esp_system.h"
#include <time.h>
#include "bsp_data_spi_bus.h"

extern bool interrupt;

bool has_new_request();

void task_manager();

typedef enum
{
    RFID,
    FINGER
} attendance_type;

typedef struct
{
    attendance_type type;
    char card_uid[21];
    uint16_t finger_id
} attendance_event_t;

esp_err_t app_init(void);

esp_err_t app_user_enroll(const char *student_id, const char *enroll_type);

esp_err_t app_user_edit(User_Sheet_Object_t *updated_user);

esp_err_t app_user_delete(const char *user_id_to_delete);

void app_trigger_enroll_async(const char *id, const char *type);

#endif
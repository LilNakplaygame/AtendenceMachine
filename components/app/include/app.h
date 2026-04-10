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

typedef struct
{
    GIF_name gif_name;
    IMAGE image_name;
    Student_Sheet_Object_t student;
    char *content;
} display_t;

extern bool interrupt;

bool has_new_request();

void task_manager();

typedef struct
{
    char student_id[8];
    char name[64];
    char class[32];
    char dob[16];
    char gender[10];
} app_user_t;

typedef struct
{
    uint16_t finger_id;
    char card_uid[24];
} app_res_t;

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

extern volatile int current_enroll_status;

extern char async_message[64];

esp_err_t app_init(void);

esp_err_t app_user_enroll(const char *student_id, const char *enroll_type, app_res_t *out_res);

esp_err_t app_user_delete(const char *mssv, int finger_id);

esp_err_t app_user_update(const app_user_t *info);

esp_err_t app_user_list(char *buffer, size_t max_len);

void app_trigger_enroll_async(const char *id, const char *type);

#endif
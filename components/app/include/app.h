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

typedef struct
{
    GIF_name gif_name;
    IMAGE_ADDRESS image_name;
} display_t;

void task_manager();

typedef struct
{
    char student_id[32];
    char name[64];
    char class[32];
} app_user_t;

typedef struct
{
    uint16_t finger_id;
    char card_uid[24];
} app_res_t;

esp_err_t app_init(void);

esp_err_t app_user_enroll(const app_user_t *info, app_res_t *out_res);

esp_err_t app_user_delete(const char *mssv, int finger_id);

esp_err_t app_user_update(const app_user_t *info);

esp_err_t app_user_list(char *buffer, size_t max_len);

#endif
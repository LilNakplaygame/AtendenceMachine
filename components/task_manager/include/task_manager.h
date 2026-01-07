#pragma once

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
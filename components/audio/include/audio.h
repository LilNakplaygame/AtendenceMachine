#ifndef __AUDIO_H__
#define __AUDIO_H__

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "semaphore.h"
#include "driver/gpio.h"
#include "SDcard.h"
#include "esp_log.h"
#include "W25Q.h"
#include "driver/i2s_std.h"
#include "esp_check.h"

esp_err_t Speaker_Init();
esp_err_t Speaker_Speak(const char *path);
void Speaker_Stop(void);
void audio_set_volume(uint8_t vol);
bool audio_is_playing(void);

#endif
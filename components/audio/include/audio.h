#ifndef __AUDIO_H__
#define __AUDIO_H__

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "semaphore.h"
#include "driver/i2s.h"
#include "driver/gpio.h"
#include "SDcard.h"
#include "esp_log.h"
#include "W25Q.h"
#include "driver/dac_continuous.h"

void audio_init();
void audio_speak_path(char *path);
void audio_speak_eeprom(uint32_t address, size_t size);
void audio_test(uint8_t *data, size_t size);
#endif
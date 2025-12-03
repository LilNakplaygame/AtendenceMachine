#ifndef __AUDIO_H__
#define __AUDIO_H__

#include "driver/dac_continuous.h"

void audio_init();
void audio_write_path(char *path);
void audio_speak(uint32_t address, size_t size);
#endif
#ifndef __SDCARD_H__
#define __SDCARD_H__

#include <esp_err.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>
#include <dirent.h>
#include <sys/stat.h>
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include <errno.h>

extern esp_err_t ret;

#define SDCARD_MOSI 13
#define SDCARD_MISO 12
#define SDCARD_SCLK 14
#define SDCARD_CS 27

typedef struct
{
    FILE *output_file;     // Con trỏ tới file output.bin
    uint16_t *line_buffer; // Con trỏ tới bộ đệm dòng
    uint32_t width;        // Chiều rộng ảnh
} converter_data_t;

void SDcard_Init();
long SDcard_GetSize(const char *path);
void SDcard_Read(const char *path, uint16_t *chunk_byte, uint32_t offset, uint16_t chunk_size);
void SDcard_delete(const char *path);
void SDcard_list(const char *base_path, int depth);

#endif
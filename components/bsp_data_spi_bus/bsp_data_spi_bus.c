#include <stdio.h>
#include "bsp_data_spi_bus.h"
#include <driver/spi_master.h>
#include "esp_log.h"

#define DATA_MOSI 13
#define DATA_MISO 26
#define DATA_SCLK 14
#define DATA_MAX_TRANSFER_SIZE 51200

static const char *TAG = "DATA_BUS_INIT";

const GIF_infor GIF_infor_array[GIF_NUM] = {
    {.addr = 0x000000, .n_frame = 11, .audio_path = "/sdcard/HP.WAV"},
    {.addr = 0x1A2000, .n_frame = 3, .audio_path = "/sdcard/2011.WAV"},
    {.addr = 0x214000, .n_frame = 8, .audio_path = "/sdcard/2010.WAV"},
    {.addr = 0x344000, .n_frame = 5, .audio_path = "/sdcard/83.WAV"}};

const IMAGE_infor image_path_array[IMAGE_NUM] = {
    {.image_path = "/sdcard/image/access.bin", .audio_path = "AC.WAV"},
    {.image_path = "/sdcard/image/deny.bin", .audio_path = ""},
    {.image_path = "/sdcard/image/register.bin", .audio_path = ""},
    {.image_path = "/sdcard/image/finger.bin", .audio_path = ""},
    {.image_path = "/sdcard/image/card.bin", .audio_path = ""},
    {.image_path = "/sdcard/image/success.bin", .audio_path = ""},
    {.image_path = "/sdcard/image/sync.bin", .audio_path = ""}};

esp_err_t data_spi_bus_init(void)
{
    spi_bus_config_t cfg = {
        .mosi_io_num = DATA_MOSI,
        .miso_io_num = DATA_MISO,
        .sclk_io_num = DATA_SCLK,
        .quadhd_io_num = -1,
        .quadwp_io_num = -1,
        .max_transfer_sz = DATA_MAX_TRANSFER_SIZE,
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &cfg, SPI_DMA_CH2);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "bus init failed");
        return err;
    }
    ESP_LOGI(TAG, "data bus init success!");
    return ESP_OK;
}

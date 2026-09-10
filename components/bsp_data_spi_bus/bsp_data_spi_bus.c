#include <stdio.h>
#include "bsp_data_spi_bus.h"
#include <driver/spi_master.h>
#include "driver/gpio.h"
#include "esp_log.h"

#define DATA_MOSI 37
#define DATA_MISO 39
#define DATA_SCLK 38
#define DATA_MAX_TRANSFER_SIZE 51200

#define SDCARD_CS_PIN 36

static const char *TAG = "DATA_BUS_INIT";

const GIF_infor GIF_infor_array[GIF_NUM] = {
    {.addr = 0x000000, .n_frame = 11, .audio_path = "/sdcard/HP.WAV"},
    {.addr = 0x1A2000, .n_frame = 3, .audio_path = "/sdcard/2011.WAV"},
    {.addr = 0x214000, .n_frame = 8, .audio_path = "/sdcard/2010.WAV"},
    {.addr = 0x344000, .n_frame = 5, .audio_path = "/sdcard/83.WAV"}};

const IMAGE_infor image_path_array[IMAGE_NUM] = {
    {.image_path = "/sdcard/image/access.bin", .audio_path = "/sdcard/AC.WAV"},
    {.image_path = "/sdcard/image/deny.bin", .audio_path = "/sdcard/DN.WAV"},
};

const char *EVENT_NAME_MESSAGE[EVENT_NUM] = {
    [REGISTER] = "Enrolling Fingerprint",
    [FINGERPRINT] = "Authenticating Fingerprint",
    [CARD] = "Authenticating Card",
    [SUCCESS] = "Login Successful",
    [DATASYNCH] = "Synchronizing Data",
};

esp_err_t data_spi_bus_init(void)
{
    // 1. Khởi tạo chân SDCARD_CS ở mức HIGH (Inactive)
    gpio_config_t cs_conf = {
        .pin_bit_mask = (1ULL << SDCARD_CS_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cs_conf);
    gpio_set_level(SDCARD_CS_PIN, 1);

    // 2. Kéo trở Pull-up nội cho đường MISO, MOSI và chân CS chống trôi nổi tín hiệu
    gpio_pullup_en(DATA_MISO);
    gpio_pullup_en(DATA_MOSI);
    gpio_pullup_en(SDCARD_CS_PIN);

    // 3. Khởi tạo bus SPI2 dành riêng cho thẻ nhớ SD
    spi_bus_config_t cfg = {
        .mosi_io_num = DATA_MOSI,
        .miso_io_num = DATA_MISO,
        .sclk_io_num = DATA_SCLK,
        .quadhd_io_num = -1,
        .quadwp_io_num = -1,
        .max_transfer_sz = DATA_MAX_TRANSFER_SIZE,
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "bus init failed");
        return err;
    }

    // Đảm bảo Pull-up cho MISO và nâng Drive Strength tối đa (Level 3) chống suy hao xung trên PCB
    gpio_pullup_en(DATA_MISO);
    gpio_set_drive_capability(DATA_MOSI, GPIO_DRIVE_CAP_3);
    gpio_set_drive_capability(DATA_SCLK, GPIO_DRIVE_CAP_3);
    gpio_set_drive_capability(SDCARD_CS_PIN, GPIO_DRIVE_CAP_3);

    return ESP_OK;
}


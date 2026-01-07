#ifndef __W25Q_H__
#define __W25Q_H__

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"

#define W25Q_MOSI 13
#define W25Q_MISO 26
#define W25Q_SCLK 14
#define W25Q_CS 19
#define W25Q_MAX_TRANSFER_SIZE 38400 * 2
#define W25Q_CLK_SPEED 20 * 1000 * 1000

#define W25Q_ENABLE_RESET 0x66
#define W25Q_RESET 0x99
#define W25Q_WRITE_ENABLE 0x06
#define W25Q_WRITE_DISABLE 0x04
#define W25Q_ERASE 0xC7

#define STATUS_REG_1_READ 0x05
#define STATUS_REG_1_WRITE 0x01
#define BUSY_BIT 0

typedef enum
{
    BLOCK_4KB = 0x20,
    BLOCK_32KB = 0x52,
    BLOCK_64KB = 0xD8
} block_erase;

typedef struct
{
    uint32_t addr;
    int n_frame;
    char *audio_path;
} GIF_infor;

typedef enum
{
    GIF_HAPPYBIRTHDAY,
    GIF_20_11,
    GIF_20_10,
    GIF_8_3,
    NUM
} GIF_name;

extern const GIF_infor GIF_infor_array[NUM];

typedef enum
{
    ACCESS = 0x402000,
    DENY = 0x428000,
    REGISTER = 0x44E000,
    FINGERPRINT = 0x474000,
    CARD = 0x49A000,
    SUCCESS = 0x4C0000,
    DATASYNCH = 0x4E6000
} IMAGE_ADDRESS;

void W25Q_init();
void W25Q_reset();
void W25Q_enable_write();
void W25Q_disable_write();
bool W25Q_check_status_reg_bit(uint8_t reg, uint8_t bit);
void W25Q_wait_busy_bit();
void W25Q_program_page(uint32_t address, uint8_t *data, size_t data_size);
void W25Q_read(uint32_t address, uint8_t *data, size_t data_size);
void W25Q_erase_chip();
void W25Q_erase(uint32_t address, block_erase block);
void W25Q_erase_image(uint32_t address);
void W25Q_program_image(uint32_t address);

#endif
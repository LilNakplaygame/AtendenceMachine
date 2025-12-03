#ifndef __W25Q_H__
#define __W25Q_H__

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
    frame1 = 0x000000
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
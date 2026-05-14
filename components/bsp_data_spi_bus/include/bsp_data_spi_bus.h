#pragma once
#include <esp_err.h>

typedef struct
{
    uint32_t addr;
    int n_frame;
    char *audio_path;
} GIF_infor;

typedef struct
{
    char *image_path;
    char *audio_path;
} IMAGE_infor;

typedef enum
{
    GIF_HAPPYBIRTHDAY,
    GIF_20_11,
    GIF_20_10,
    GIF_8_3,
    GIF_NUM
} GIF_name;

extern const GIF_infor GIF_infor_array[GIF_NUM];

typedef enum
{
    ACCESS,
    DENY,
    IMAGE_NUM
} IMAGE;

typedef enum
{
    REGISTER,
    FINGERPRINT,
    CARD,
    SUCCESS,
    DATASYNCH,
    EVENT_NUM,
    SCREENOFF,
    SHOWINFO = -1
} EVENT_NAME;

extern const char *EVENT_NAME_MESSAGE[EVENT_NUM];

extern const IMAGE_infor image_path_array[IMAGE_NUM];

/**
 * @brief Cấu hình spi bus cho eeprom và SDcard
 * @return
 * - ESP_OK nếu thành công.
 * - Mã lỗi nếu có lỗi
 */
esp_err_t data_spi_bus_init(void);

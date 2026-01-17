#include "audio.h"

#define SAMPLE_RATE 44100

#define SPEAKER_DOUT 25
#define SPEAKER_BCLK 26
#define BUFFER_SIZE 2048

static const char *TAG = "SPEAKER";

static i2s_chan_handle_t speaker_handle;

static uint8_t *buffer = NULL;

esp_err_t Speaker_Init()
{
    i2s_chan_config_t speaker_chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    esp_err_t err = i2s_new_channel(&speaker_chan_cfg, &speaker_handle, NULL);
    ESP_RETURN_ON_ERROR(err, TAG, "init new i2s channel failed");
    i2s_std_config_t speaker_i2s_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = SPEAKER_BCLK,
            .ws = I2S_GPIO_UNUSED,
            .dout = SPEAKER_DOUT,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    err = i2s_channel_init_std_mode(speaker_handle, &speaker_i2s_config);
    if (err != ESP_OK)
    {
        return err;
    }

    buffer = calloc(BUFFER_SIZE, sizeof(uint8_t));
    if (!buffer)
    {
        return ESP_ERR_NO_MEM;
    }
    return err;
}

esp_err_t Speaker_Speak(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file)
    {
        return ESP_FAIL;
    }
    size_t file_size = SDcard_GetSize(path);
    size_t written_size = 0;
    while (written_size < file_size)
    {
        size_t read_size = fread(buffer, sizeof(uint8_t), BUFFER_SIZE, file);
        i2s_channel_write(speaker_handle, buffer, read_size, &written_size, portMAX_DELAY);
    }
    fclose(file);
    return ESP_OK;
}
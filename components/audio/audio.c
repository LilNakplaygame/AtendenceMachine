#include "audio.h"
#include <string.h>

#define SAMPLE_RATE 16000

#define SPEAKER_DOUT 48
#define SPEAKER_BCLK 45
#define SPEAKER_WS 35
#define SPEAKER_SD 47

#define BUFFER_SIZE 4096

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
            .ws = SPEAKER_WS,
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
        ESP_LOGE("AUDIO", "Failed to open file: %s", path);
        return ESP_FAIL;
    }
    else
    {
        printf("%s\n", path);
    }
    size_t chunk_written = 0;
    gpio_set_level(SPEAKER_SD, 0);
    i2s_channel_enable(speaker_handle);
    memset(buffer, 0, BUFFER_SIZE);
    for (int i = 0; i < 5; i++)
    {
        i2s_channel_write(speaker_handle, buffer, BUFFER_SIZE, &chunk_written, portMAX_DELAY);
    }
    gpio_set_level(SPEAKER_SD, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    bool is_first_chunk = true;
    while (true)
    {
        size_t read_size = fread(buffer, 1, BUFFER_SIZE, file);
        if (read_size == 0)
        {
            break;
        }
        if (is_first_chunk)
        {
            int16_t *samples = (int16_t *)buffer;
            int sample_count = read_size / 2;

            for (int i = 0; i < sample_count; i++)
            {
                float fade_factor = (float)i / sample_count;
                samples[i] = (int16_t)(samples[i] * fade_factor);
            }
            is_first_chunk = false;
        }
        i2s_channel_write(speaker_handle, buffer, read_size, &chunk_written, portMAX_DELAY);
        vTaskDelay(1);
    }

    memset(buffer, 0, BUFFER_SIZE);
    i2s_channel_write(speaker_handle, buffer, BUFFER_SIZE, &chunk_written, portMAX_DELAY);

    gpio_set_level(SPEAKER_SD, 0);
    vTaskDelay(pdMS_TO_TICKS(10));

    i2s_channel_disable(speaker_handle);
    fclose(file);

    return ESP_OK;
}

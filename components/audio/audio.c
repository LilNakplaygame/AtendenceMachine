#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "semaphore.h"
#include "driver/i2s.h"
#include "driver/gpio.h"
#include "audio.h"
#include "SDcard.h"
#include "esp_log.h"
#include "W25Q.h"
#include "data.h"

#define SAMPLE_RATE 22050
#define BUFFER_SIZE 1024
#define READBUFFER_SIZE 5120
#define TAG "AUDIO"

dac_continuous_handle_t dac1;
QueueHandle_t que;

static bool IRAM_ATTR audio_done_cb(dac_continuous_handle_t handle, const dac_event_data_t *event, void *user_data)
{
    BaseType_t need_awoke;
    if (xQueueIsQueueFullFromISR(que))
    {
        dac_event_data_t dummy;
        xQueueReceiveFromISR(que, &dummy, &need_awoke);
    }
    xQueueSendFromISR(que, event, &need_awoke);
    return need_awoke;
}

static void audio_write_data(dac_continuous_handle_t handle, uint8_t *data, size_t data_size)
{
    dac_event_data_t evt_data;
    while (1)
    {
        size_t byte_written = 0;
        while (byte_written < data_size)
        {
            xQueueReceive(que, &evt_data, portMAX_DELAY);
            // printf("Playing ...... \n");
            size_t loaded_bytes = 0;
            ESP_ERROR_CHECK(dac_continuous_write_asynchronously(handle, evt_data.buf, evt_data.buf_size,
                                                                data + byte_written, data_size - byte_written, &loaded_bytes));
            byte_written += loaded_bytes;
        }
    }
}

void audio_init()
{
    dac_continuous_config_t dac1_cfg = {
        .chan_mask = DAC_CHANNEL_MASK_ALL,
        .desc_num = 5,
        .buf_size = BUFFER_SIZE,
        .freq_hz = SAMPLE_RATE,
        .offset = 0,
        .clk_src = DAC_DIGI_CLK_SRC_APLL,
        .chan_mode = DAC_CHANNEL_MODE_SIMUL,
    };
    ESP_ERROR_CHECK(dac_continuous_new_channels(&dac1_cfg, &dac1));
    que = xQueueCreate(10, sizeof(dac_event_data_t));
    assert(que);
    dac_event_callbacks_t cb = {
        .on_convert_done = audio_done_cb,
        .on_stop = NULL,
    };
    ESP_ERROR_CHECK(dac_continuous_register_event_callback(dac1, &cb, que));
    ESP_ERROR_CHECK(dac_continuous_enable(dac1));
    ESP_LOGI(TAG, "DAC initialized success, DAC DMA is ready");
    ESP_ERROR_CHECK(dac_continuous_start_async_writing(dac1));
}

void audio_speak(uint32_t address, size_t size)
{
    uint8_t *readbuffer = (uint8_t *)malloc(sizeof(uint8_t) * size);
    if (!readbuffer)
    {
        ESP_LOGE(TAG, "out of memory!");
        return;
    }
    W25Q_read(address, readbuffer, size);
    audio_write_data(dac1, readbuffer, size);
}

void audio_write_path(char *path)
{
    FILE *file = fopen("/sdcard/HP9.WAV", "rb");
    if (!file)
    {
        ESP_LOGE(TAG, "mo file that bai");
        return;
    }
    /*
    uint8_t **readbuffer = (uint8_t **)malloc(2 * sizeof(uint8_t *));
    if (!readbuffer)
    {
        ESP_LOGE(TAG, "khong du memory");
    }
    readbuffer[0] = malloc(READBUFFER_SIZE);
    if (!readbuffer[0])
    {
        ESP_LOGE(TAG, "khong du memory");
    }
    readbuffer[1] = malloc(READBUFFER_SIZE);
    if (!readbuffer[1])
    {
        ESP_LOGE(TAG, "khong du memory");
    }
    size_t readbuffer_size = fread(readbuffer[0], 1, READBUFFER_SIZE, file);
    readbuffer_size = fread(readbuffer[1], 1, READBUFFER_SIZE, file);
    int index = 0;
    audio_write_data(dac1, (uint8_t *)readbuffer[index], READBUFFER_SIZE);
    while (readbuffer_size > 0 && xSemaphoreTake(transmit_audio_file_sema, portMAX_DELAY) == true)
    {
        readbuffer_size = fread(readbuffer[index], 1, READBUFFER_SIZE, file);
        index = (index + 1) % 2;
        audio_write_data(dac1, (uint8_t *)readbuffer[index], READBUFFER_SIZE);
    }
    audio_write_data(dac1, (uint8_t *)readbuffer[index], READBUFFER_SIZE);
    */
    fseek(file, 100, SEEK_SET);
    uint8_t *readbuffer = malloc(41012);
    for (int i = 0; i < 12; i++)
    {
        readbuffer[i] = i * 10;
    }
    fread(&readbuffer[12], 1, 41000, file);
    audio_write_data(dac1, (uint8_t *)readbuffer, 41012);
}

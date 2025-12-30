#include "audio.h"

#define SAMPLE_RATE 22050
#define BUFFER_SIZE 1024
#define TAG "AUDIO"
#define CHUNK_SIZE 10240

dac_continuous_handle_t dac1;
QueueHandle_t que;
extern SemaphoreHandle_t spi_mutex;

uint8_t silent_buffer[BUFFER_SIZE] = {[0 ...(BUFFER_SIZE - 1)] = 128};

static bool IRAM_ATTR
audio_done_cb(dac_continuous_handle_t handle, const dac_event_data_t *event, void *user_data)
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
    for (int i = 0; i < 5; i++)
    {
        size_t loaded_bytes = 0;
        xQueueReceive(que, &evt_data, portMAX_DELAY);
        ESP_ERROR_CHECK(dac_continuous_write_asynchronously(handle, evt_data.buf, evt_data.buf_size,
                                                            silent_buffer, BUFFER_SIZE, &loaded_bytes));
    }
}

void audio_init()
{
    dac_continuous_config_t dac1_cfg = {
        .chan_mask = DAC_CHANNEL_MASK_CH0,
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

void audio_speak_eeprom(uint32_t address, size_t size)
{
    uint8_t *readbuffer = (uint8_t *)malloc(sizeof(uint8_t) * size);
    if (!readbuffer)
    {
        ESP_LOGE(TAG, "out of memory!");
        return;
    }
    W25Q_read(address, readbuffer, size);
    audio_write_data(dac1, readbuffer, size);
    return;
}

void audio_speak_path(char *path)
{
    FILE *file = fopen(path, "rb");
    if (!file)
    {
        ESP_LOGE(TAG, "mo file that bai");
        return;
    }
    fseek(file, 0, SEEK_SET);
    size_t file_size = SDcard_GetSize(path);
    uint8_t *readbuffer = malloc(file_size); // heap_caps_malloc(file_size, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    printf("read file\n");
    xSemaphoreTake(spi_mutex, portMAX_DELAY);
    fread(readbuffer, file_size, 1, file);
    xSemaphoreGive(spi_mutex);
    printf("read file done\n");
    for (int i = 0; i < 1; i++)
    {
        audio_write_data(dac1, readbuffer, file_size);
    }

    fclose(file);
    free(readbuffer);
    return;
}

void audio_test(uint8_t *test, size_t size)
{
    audio_write_data(dac1, (uint8_t *)test, size);
}
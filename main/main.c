#include <stdio.h>
#include <string.h>
#include "driver/dac_oneshot.h"
#include "TFT.h"
#include "W25Q.h"
#include "PNG_converter.h"
#include "wifi_station.h"
#include "http_cli.h"
#include "audio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_task_wdt.h"
#include "esp_log.h"
#include "time.h"
#include "rom/ets_sys.h"
#include "esp_system.h"
#include <time.h>
#include "data.h"

TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;

void init()
{
    TFT_SPI_init();
    TFT_gpio_init();
    TFT_Init();
    W25Q_init();
    audio_init();
}

void TFT_task(void *pvParameters)
{
    while (1)
    {
        GIF_name name = GIF_20_11;
        vTaskResume(audio_task_handle);
        TFT_ShowGIF(name);
        printf("TFT task \n");
        for (int i = 0; i < 4; i++)
        {
            TFT_ShowGIF(name);
        }
        vTaskSuspend(TFT_task_handle);
    }
}

void audio_task(void *pvParameters)
{
    vTaskSuspend(audio_task_handle);
    while (1)
    {
        audio_speak(0x300000, 55040);
        printf("audio task \n");
        vTaskSuspend(audio_task_handle);
    }
}

void app_main(void)
{
    // Demo chuyển đổi ảnh từ PNG sang BIN rồi xuất ra màn hình và xóa file đó
    init();
    TFT_FillScreen(TFT_RED);
    vTaskDelay(pdMS_TO_TICKS(2000));
    /*
    uint16_t *image = malloc(128 * 128 * sizeof(uint16_t));
    convert_png_to_bin_on_sd("/sdcard/CEEC.PNG", "/sdcard/CEEC.BIN");
    SDcard_ReadImage("/sdcard/CEEC.BIN", 128, 128, image);
    TFT_DrawImage(0, 0, 128, 128, image);
    SDcard_delete("/sdcard/CEEC.BIN");
    */
    // wifi_init_sta();
    // http_cli_fetch();
    // generate_image("A picture about black dog");
    /*
    uint32_t chunk = 256;
    uint32_t add = 0x300000;
    W25Q_erase(0x300000, BLOCK_64KB);
    for (int i = 0; i < 215; i++)
    {
        W25Q_program_page(add, &data[chunk * i], chunk);
        add += chunk;
    }
    */
    xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 1, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 2048, NULL, 1, &audio_task_handle);
}
#include <stdio.h>
#include <string.h>
#include "driver/dac_oneshot.h"
#include "TFT.h"
#include "W25Q.h"
#include "SDcard.h"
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
#include "data_test.h"

TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;

SemaphoreHandle_t spi_mutex;

void init()
{
    TFT_SPI_init();
    TFT_gpio_init();
    TFT_Init();
    W25Q_init();
    SDcard_Init();
    audio_init();
}

void TFT_task(void *pvParameters)
{
    while (1)
    {
        GIF_name name = GIF_HAPPYBIRTHDAY;
        TFT_ShowGIF(name);
        printf("TFT task \n");
        for (int i = 0; i < 4; i++)
        {
            TFT_ShowGIF(name);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void audio_task(void *pvParameters)
{
    audio_speak_path("/sdcard/HP9.WAV");
    while (1)
    {

        printf("audio task \n");
        vTaskDelay(pdMS_TO_TICKS(20000));
    }
}

void app_main(void)
{
    spi_mutex = xSemaphoreCreateMutex();
    init();
    TFT_FillScreen(TFT_RED);
    SDcard_list("/sdcard", 0);
    vTaskDelay(pdMS_TO_TICKS(2000));
    xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 1, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 2048, NULL, 1, &audio_task_handle);
}
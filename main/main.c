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
#include "app.h"

TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;

SemaphoreHandle_t spi_mutex;

GIF_name gif_name = GIF_HAPPYBIRTHDAY;
IMAGE_ADDRESS image_name = ACCESS;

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
    // vTaskSuspend(TFT_task_handle);
    while (1)
    {
        printf("TFT task \n");
        TFT_ShowImage(image_name);
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (1)
        {
            vTaskResume(audio_task_handle);
            for (int i = 0; i < 4; i++)
            {
                TFT_ShowGIF(gif_name);
            }
        }
        TFT_FillScreen(TFT_WHITE);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void audio_task(void *pvParameters)
{
    // vTaskSuspend(audio_task_handle);
    while (1)
    {
        printf("audio task \n");
        audio_speak_path(GIF_infor_array[gif_name].audio_path);
        vTaskSuspend(audio_task_handle);
    }
}

void app_main(void)
{
    // spi_mutex = xSemaphoreCreateMutex();
    // init();
    // TFT_FillScreen(TFT_RED);
    // SDcard_list("/sdcard", 0);
    // vTaskDelay(pdMS_TO_TICKS(2000));
    // xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 1, &TFT_task_handle);
    // xTaskCreate(audio_task, "audio_task", 2048, NULL, 1, &audio_task_handle);
    app_init();
}
#include <stdio.h>
#include "task_manager.h"

TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;
TaskHandle_t send_task_handle = NULL;

QueueHandle_t QueuetoTFT;
QueueHandle_t QueuetoSpeaker;

void init()
{
    TFT_SPI_init();
    TFT_gpio_init();
    TFT_Init();
    W25Q_init();
    SDcard_Init();
    audio_init();
}

void send_task(void *pvParameters)
{
    display_t *display = (display_t *)malloc(sizeof(display_t));
    while (1)
    {
        display->gif_name = GIF_HAPPYBIRTHDAY;
        display->image_name = DATASYNCH;
        printf("start\n");
        xQueueSend(QueuetoTFT, (void *)&display, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(20000));
    }
    free(display);
}

void TFT_task(void *pvParameters)
{
    display_t *display;
    while (1)
    {
        xQueueReceive(QueuetoTFT, (void *)&display, portMAX_DELAY);
        printf("TFT task \n");
        TFT_Unsleep();
        TFT_ShowImage(display->image_name);
        vTaskDelay(pdMS_TO_TICKS(2000));
        if (display->gif_name != -1)
        {
            xQueueSend(QueuetoSpeaker, (void *)&display, portMAX_DELAY);
            for (int i = 0; i < 4; i++)
            {
                TFT_ShowGIF(display->gif_name);
            }
        }
        TFT_FillScreen(TFT_WHITE);
        vTaskDelay(pdMS_TO_TICKS(100));
        TFT_Sleep();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void audio_task(void *pvParameters)
{
    display_t *display;
    while (1)
    {
        xQueueReceive(QueuetoSpeaker, (void *)&display, portMAX_DELAY);
        printf("audio task \n");
        audio_speak_path(GIF_infor_array[display->gif_name].audio_path);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void task_manager()
{
    init();
    TFT_FillScreen(TFT_RED);
    SDcard_list("/sdcard", 0);
    vTaskDelay(pdMS_TO_TICKS(2000));
    QueuetoSpeaker = xQueueCreate(3, sizeof(display_t *));
    QueuetoTFT = xQueueCreate(3, sizeof(display_t *));
    xTaskCreate(send_task, "send_task", 2048, NULL, 1, &send_task_handle);
    xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 2, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 2048, NULL, 2, &audio_task_handle);
}
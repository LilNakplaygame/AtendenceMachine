#include <stdio.h>
#include "task_manager.h"
#include "esp_timer.h"
#include "Sheet.h"
TaskHandle_t TFT_task_handle = NULL;
TaskHandle_t audio_task_handle = NULL;
TaskHandle_t send_task_handle = NULL;

QueueHandle_t QueuetoTFT;
QueueHandle_t QueuetoSpeaker;

bool interrupt = false;

void Init()
{
    // wifi_init_sta();
    // _http_client_init();
    TFT_Init();
    data_spi_bus_init();
    W25Q_init();
    SDcard_Init();
    Sheet_CreateSheet();
    //  Speaker_Init();
}

bool has_new_request()
{
    return (uxQueueMessagesWaiting(QueuetoTFT) > 0);
}

void send_task(void *pvParameters)
{
    display_t *display = (display_t *)malloc(sizeof(display_t));
    while (1)
    {
        display->gif_name = GIF_HAPPYBIRTHDAY;
        display->image_name = DENY;
        printf("start\n");
        xQueueSend(QueuetoTFT, (void *)&display, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
    free(display);
}

void TFT_task(void *pvParameters)
{
    display_t *display;
    while (1)
    {
        xQueueReceive(QueuetoTFT, (void *)&display, portMAX_DELAY);
        interrupt = false;
        TFT_Unsleep();
        TFT_ShowImageFromSD(display->image_name);

        TickType_t start_tick = xTaskGetTickCount();
        while (xTaskGetTickCount() - start_tick < pdMS_TO_TICKS(2000))
        {
            if (has_new_request())
            {
                interrupt = true;
                break;
            }
        }
        if (interrupt)
            continue;
        if (display->gif_name != -1)
        {
            xQueueSend(QueuetoSpeaker, (void *)&display, portMAX_DELAY);
            for (int i = 0; i < 4; i++)
            {
                if (interrupt)
                    break;
                TFT_ShowGIFfromEEPROM(display->gif_name);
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
        // Speaker_Speak(GIF_infor_array[display->gif_name].audio_path);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void task_manager()
{
    Init();
    TFT_FillScreen(TFT_RED);
    SDcard_list("/sdcard", 0);
    QueuetoSpeaker = xQueueCreate(1, sizeof(display_t *));
    QueuetoTFT = xQueueCreate(1, sizeof(display_t *));
    Student_Sheet_Object_t stu = {
        .student_id = "24521577",
        .name = "nguyen luong tan",
        .clazz = "KTMT2024.3",
        .card_uid = "1234546",
        .finger_uid = 10};
    Sheet_Enroll(&stu);
    Sheet_Enroll(&stu);
    Sheet_Enroll(&stu);
    strcpy(stu.clazz, "KTMT2024");
    esp_err_t err = Sheet_Update(&stu);
    if (err == ESP_OK)
    {
        printf("Đã cập nhật thành công!\n");
    }
    else
    {
        printf("Lỗi cập nhật\n");
    }
    bool r = false;
    Sheet_Search(&stu, &r);
    printf("Ket qua tim kiem: %d\n", r);
    Sheet_Delete(&stu);
    xTaskCreate(send_task, "send_task", 2048, NULL, 1, &send_task_handle);
    xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 2, &TFT_task_handle);
    xTaskCreate(audio_task, "audio_task", 2048, NULL, 2, &audio_task_handle);
}
// #include <stdio.h>
// #include "task_manager.h"
// #include "esp_timer.h"
// #include "Sheet.h"
// #include "data_sync.h"

// TaskHandle_t TFT_task_handle = NULL;
// TaskHandle_t audio_task_handle = NULL;
// TaskHandle_t send_task_handle = NULL;

// QueueHandle_t QueuetoTFT;
// QueueHandle_t QueuetoSpeaker;

// bool interrupt = false;

// void Init()
// {
//     wifi_init_sta();
//     _http_client_init();
//     TFT_Init();
//     data_spi_bus_init();
//     W25Q_init();
//     SDcard_Init();
//     Speaker_Init();
//     Sheet_ClearAll();
// }

// bool has_new_request()
// {
//     return (uxQueueMessagesWaiting(QueuetoTFT) > 0);
// }

// void send_task(void *pvParameters)
// {
//     display_t *display = (display_t *)malloc(sizeof(display_t));
//     while (1)
//     {
//         display->gif_name = GIF_HAPPYBIRTHDAY;
//         display->image_name = SUCCESS;
//         xQueueSend(QueuetoTFT, (void *)&display, portMAX_DELAY);
//         vTaskDelay(pdMS_TO_TICKS(15000));
//     }
//     free(display);
// }

// void TFT_task(void *pvParameters)
// {
//     display_t *display;
//     while (1)
//     {
//         xQueueReceive(QueuetoTFT, (void *)&display, portMAX_DELAY);
//         interrupt = false;
//         TFT_Unsleep();
//         TFT_ShowImageFromSD(display->image_name);
//         TickType_t start_tick = xTaskGetTickCount();
//         while (xTaskGetTickCount() - start_tick < pdMS_TO_TICKS(2000))
//         {
//             if (has_new_request())
//             {
//                 interrupt = true;
//                 break;
//             }
//         }
//         if (interrupt)
//             continue;
//         if (display->gif_name != -1)
//         {
//             xQueueSend(QueuetoSpeaker, (void *)&display, portMAX_DELAY);
//             for (int i = 0; i < 4; i++)
//             {
//                 if (interrupt)
//                     break;
//                 TFT_ShowGIFfromEEPROM(display->gif_name);
//             }
//         }
//         TFT_FillScreen(TFT_WHITE);
//         vTaskDelay(pdMS_TO_TICKS(100));
//         TFT_Sleep();
//         vTaskDelay(pdMS_TO_TICKS(100));
//     }
// }

// void audio_task(void *pvParameters)
// {
//     display_t *display;
//     while (1)
//     {
//         xQueueReceive(QueuetoSpeaker, (void *)&display, portMAX_DELAY);
//         Speaker_Speak(GIF_infor_array[display->gif_name].audio_path);
//         vTaskDelay(pdMS_TO_TICKS(100));
//     }
// }

// void Test_Sheet()
// {
//     Student_Sheet_Object_t stu = {
//         .student_id = "24521588",
//         .name = "nguyen luong tan",
//         .clazz = "KTMT2024.3",
//         .card_uid = "123456",
//         .finger_uid = 10,
//         .birthday = 1234567,
//         .ismale = 1,
//     };
//     Sheet_Enroll(&stu);
//     vTaskDelay(pdMS_TO_TICKS(5000));
//     strcpy(stu.clazz, "KTMT2024");
//     Sheet_Update(&stu);
// }

// void test_log()
// {
//     bool result = false;

//     Student_Sheet_Object_t stu = {
//         .finger_uid = 10};
//     Sheet_Search(&stu, &result);
//     if (result)
//     {
//         Log_Sheet_Object_t obj = {
//             .timestamp = 9876,
//             .student_data = stu};
//         Sheet_LogCheckIn(&obj);
//         printf("%lld", obj.student_data.birthday);
//     }

//     Student_Sheet_Object_t stu1 = {
//         .card_uid = "123456"};
//     Sheet_Search(&stu1, &result);
//     if (result)
//     {
//         Log_Sheet_Object_t obj = {
//             .timestamp = 6543,
//             .student_data = stu1};
//         Sheet_LogCheckIn(&obj);
//     }
//     Sheet_Delete(&stu);

//     data_sync_execute_process();
// }

// void task_manager()
// {
//     Init();
//     TFT_FillScreen(TFT_RED);
//     // prompt_content();
//     Test_Sheet();
//     test_log();
//     vTaskDelay(pdMS_TO_TICKS(5000));
//     ESP_LOGW("MAIN", "start main task");
//     QueuetoSpeaker = xQueueCreate(1, sizeof(display_t *));
//     QueuetoTFT = xQueueCreate(1, sizeof(display_t *));
//     xTaskCreate(send_task, "send_task", 2048, NULL, 1, &send_task_handle);
//     xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 2, &TFT_task_handle);
//     xTaskCreate(audio_task, "audio_task", 2048, NULL, 2, &audio_task_handle);
// }
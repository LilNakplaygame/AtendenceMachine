// #include <stdio.h>
// #include "task_manager.h"

// TaskHandle_t TFT_task_handle = NULL;
// TaskHandle_t audio_task_handle = NULL;
// TaskHandle_t send_task_handle = NULL;

// QueueHandle_t QueuetoTFT;
// QueueHandle_t QueuetoSpeaker;

// bool interrupt = false;

// void process_attendance_display(display_t *display, Student_Sheet_Object_t *student)
// {
//     bool is_found = false;
//     esp_err_t err = Sheet_Search(student, &is_found);
//     if (err != ESP_OK || !is_found)
//     {
//         display->image_name = DENY;
//         display->gif_name = (GIF_name)-1;
//         return;
//     }

//     display->image_name = ACCESS;
//     display->gif_name = (GIF_name)-1;
//     time_t now = time(NULL);
//     Log_Sheet_Object_t log = {
//         .timestamp = now,
//         .student_data = *student};
//     Sheet_LogCheckIn(&log);
//     struct tm current_time;
//     localtime_r(&now, &current_time);

//     time_t birth_t = (time_t)student->birthday;
//     struct tm birth_time;
//     localtime_r(&birth_t, &birth_time);

//     if (current_time.tm_mday == birth_time.tm_mday &&
//         current_time.tm_mon == birth_time.tm_mon)
//     {
//         display->gif_name = GIF_HAPPYBIRTHDAY;
//         return;
//     }
//     // Ngày 20/11 (Ngày  giáo - Áp dụng cho tất cả hoặc tùy logic của bạn)
//     if (current_time.tm_mday == 20 && current_time.tm_mon == 10) // Tháng 11
//     {
//         display->gif_name = GIF_20_11;
//         return;
//     }

//     // Logic cho Nữ (ismale == false)
//     if (!student->ismale)
//     {
//         // Ngày 8/3 (Quốc tế phụ nữ)
//         if (current_time.tm_mday == 8 && current_time.tm_mon == 2) // Tháng 3
//         {
//             display->gif_name = GIF_8_3;
//             return;
//         }

//         // Ngày 20/10 (Phụ nữ Việt Nam)
//         if (current_time.tm_mday == 20 && current_time.tm_mon == 9) // Tháng 10
//         {
//             display->gif_name = GIF_20_10;
//             return;
//         }
//     }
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
//         Student_Sheet_Object_t stu = {
//             .finger_uid = 10};
//         process_attendance_display(display, &stu);
//         xQueueSend(QueuetoTFT, (void *)&display, portMAX_DELAY);
//         data_sync_execute_process();
//         vTaskDelay(pdMS_TO_TICKS(25000));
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
//         if (display->image_name == SCREENOFF)
//         {
//             TFT_ShutDown();
//             continue;
//         }
//         if (display->image_name == -1)
//         {
//             TFT_ShowStudentInfor(&(display->student), display->content);
//             free(display);
//             vTaskDelay(pdMS_TO_TICKS(5000));
//             TFT_ShutDown();
//             continue;
//         }
//         TFT_ShowImageFromSD(display->image_name);
//         Speaker_Speak(image_path_array[display->image_name].audio_path);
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
//             TFT_ShutDown();
//         }
//     }
// }

// void audio_task(void *pvParameters)
// {
//     display_t *display;
//     while (1)
//     {
//         xQueueReceive(QueuetoSpeaker, (void *)&display, portMAX_DELAY);
//         // Speaker_Speak(GIF_infor_array[display->gif_name].audio_path);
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
//         .birthday = 12345678,
//         .ismale = 1,
//     };
//     Sheet_Enroll(&stu);
//     display_t *display = (display_t *)malloc(sizeof(display_t));
//     display->student = stu;
//     display->content = "Dang Ki Thanh Cong!";
//     display->image_name = -1;
//     xQueueSend(QueuetoTFT, (void *)&display, portMAX_DELAY);
//     vTaskDelay(pdMS_TO_TICKS(5000));
//     strcpy(stu.clazz, "KTMT2024");
//     Sheet_Update(&stu);
// }

// // void test_log()
// // {
// //     bool result = false;

// //     Student_Sheet_Object_t stu = {
// //         .finger_uid = 10};
// //     Sheet_Search(&stu, &result);
// //     if (result)
// //     {
// //         Log_Sheet_Object_t obj = {
// //             .timestamp = 9876,
// //             .student_data = stu};
// //         Sheet_LogCheckIn(&obj);
// //         printf("%lld", obj.student_data.birthday);
// //     }

// //     Student_Sheet_Object_t stu1 = {
// //         .card_uid = "123456"};
// //     Sheet_Search(&stu1, &result);
// //     if (result)
// //     {
// //         Log_Sheet_Object_t obj = {
// //             .timestamp = 6543,
// //             .student_data = stu1};
// //         Sheet_LogCheckIn(&obj);
// //     }
// //     Sheet_Delete(&stu);

// //     data_sync_execute_process();
// // }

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
//     QueuetoSpeaker = xQueueCreate(1, sizeof(display_t *));
//     QueuetoTFT = xQueueCreate(1, sizeof(display_t *));
//     xTaskCreate(TFT_task, "TFT_task", 2048, NULL, 2, &TFT_task_handle);
//     xTaskCreate(audio_task, "audio_task", 2048, NULL, 2, &audio_task_handle);
// }

// void task_manager()
// {
//     Init();
//     TFT_FillScreen(TFT_RED);
//     SDcard_list("/sdcard", 0);
//     // prompt_content();
//     // SDcard_list("/sdcard", 0);
//     Test_Sheet();
//     // test_log();
//     vTaskDelay(pdMS_TO_TICKS(2000));
//     ESP_LOGW("MAIN", "start main task");
//     TFT_ShowImageFromSD(SUCCESS);
//     // Speaker_Speak("/sdcard/TDD.wav");
//     xTaskCreate(send_task, "send_task", 8192, NULL, 1, &send_task_handle);
// }
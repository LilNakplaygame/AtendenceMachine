// #include <stdio.h>
#include "app.h"
#include "task_manager.h"
#include "Prompt.h"
#include "SDcard.h"

void app_main(void)
{

    // task_manager();
    app_init();
    // printf("abc\n");
    vTaskDelay(pdMS_TO_TICKS(10000)); // Đợi 1 giây để các task khác khởi động ổn định
    // esp_err_t err = save_audio_content("Bắt đầu đăng kí", "/sdcard/DK.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'DK.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'DK.WAV'");
    // }
    // err = save_audio_content("Vui lòng đặt vân tay lên thiết bị", "/sdcard/F_1.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'F_1.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'F_1.WAV'");
    // }

    // err = save_audio_content("Vui lòng nhấc tay ra khỏi thiết bị", "/sdcard/F_OUT.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'F_OUT.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'F_OUT.WAV'");
    // }

    // err = save_audio_content("Vui lòng đặt vân tay lên lại thiết bị để xác nhận", "/sdcard/F_2.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'F_2.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'F_2.WAV'");
    // }

    // err = save_audio_content("Vui lòng quét thẻ để đăng ký   ", "/sdcard/CARD.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'CARD.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'CARD.WAV'");
    // }

    // err = save_audio_content("Đang tiến hành đăng kí, vui lòng đợi", "/sdcard/PROCESS.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'PROCESS.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'PROCESS.WAV'");
    // }

    // err = save_audio_content("Đăng ký thành công", "/sdcard/SUCCESS.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'SUCCESS.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'SUCCESS.WAV'");
    // }

    // err = save_audio_content("Đăng kí thất bại", "/sdcard/FAIL.WAV");
    // if (err != ESP_OK)
    // {
    //     ESP_LOGE("MAIN", "Failed to save audio content for 'FAIL.WAV'");
    // }
    // else
    // {
    //     ESP_LOGI("MAIN", "Audio content saved successfully for 'FAIL.WAV'");
    // }
    // SDcard_list("/sdcard");
}

// #include <stdio.h>
// #include <string.h>
// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"
// #include "esp_log.h"
// #include "driver/gpio.h"

// // Include thư viện NFC của bạn
// #include "nfc_service.h"

// static const char *TAG = "TEST_PN532";

// void app_main(void)
// {
//     // Đợi một chút để cổng Serial ổn định trước khi in log
//     vTaskDelay(pdMS_TO_TICKS(2000));

//     ESP_LOGW(TAG, "===============================================");
//     ESP_LOGW(TAG, "   BẮT ĐẦU CHƯƠNG TRÌNH TEST ĐỘC LẬP PN532     ");
//     ESP_LOGW(TAG, "===============================================");

//     // 1. Cấu hình chân cho PN532 (Giữ đúng chân bạn đã chọn)
//     nfc_driver_config_t nfc_config = {
//         .sda_io_num = 7,
//         .scl_io_num = 15,
//         .rst_io_num = 5,
//         .irq_io_num = -1,
//         .i2c_port_num = 0 // I2C_NUM_0
//     };

//     // 2. Khởi tạo dịch vụ NFC
//     ESP_LOGI(TAG, "Đang khởi tạo giao tiếp I2C và module PN532...");
//     nfc_service_init(&nfc_config);
//     ESP_LOGI(TAG, "Khởi tạo hoàn tất! Hãy đưa thẻ lại gần ăng-ten để test...");
//     ESP_LOGI(TAG, "===============================================");

//     // 3. Vòng lặp quét thẻ liên tục
//     nfc_tag_info_t tag;
//     while (1)
//     {
//         // Đánh thức module từ chế độ ngủ
//         nfc_service_wake();

//         // Phát sóng RF để tìm thẻ (timeout 10ms)
//         esp_err_t ret = nfc_service_check_card(&tag, 10);

//         // Cho module ngủ lại để tiết kiệm điện và tránh nóng chip
//         nfc_service_sleep();

//         // Kiểm tra xem có quét được thẻ không
//         if (ret == ESP_OK)
//         {
//             // Chuyển mảng byte UID thành chuỗi Hex (VD: A1 B2 C3 D4)
//             char uid_str[32] = {0};
//             char *ptr = uid_str;
//             for (int i = 0; i < tag.uid_len; i++)
//             {
//                 ptr += sprintf(ptr, "%02X", tag.uid[i]);
//             }

//             ESP_LOGI(TAG, "=> TING TING! PHÁT HIỆN THẺ");
//             ESP_LOGI(TAG, "=> UID CỦA THẺ LÀ: %s\n", uid_str);

//             // Bị delay 1 giây để tránh việc in log spam liên tục khi bạn giữ nguyên thẻ
//             vTaskDelay(pdMS_TO_TICKS(1000));
//         }

//         // Nghỉ 200ms trước lần quét tiếp theo để nhường CPU cho hệ thống
//         vTaskDelay(pdMS_TO_TICKS(200));
//     }
// }
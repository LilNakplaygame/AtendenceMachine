// #include <stdio.h>
#include "app.h"
#include "task_manager.h"

void app_main(void)
{
    // task_manager();
    app_init();
    // printf("abc\n");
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
// #include "app.h"
// #include "Prompt.h"
// #include "SDcard.h"

// void app_main(void)
// {
//     app_init();
//     // printf("abc\n");
//     vTaskDelay(pdMS_TO_TICKS(10000)); // Đợi 1 giây để các task khác khởi động ổn định
//     esp_err_t err = save_audio_content("Bắt đầu đăng kí", "/sdcard/DK.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'DK.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'DK.WAV'");
//     }
//     err = save_audio_content("Vui lòng đặt vân tay lên thiết bị", "/sdcard/F_1.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'F_1.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'F_1.WAV'");
//     }

//     err = save_audio_content("Vui lòng nhấc tay ra khỏi thiết bị", "/sdcard/F_OUT.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'F_OUT.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'F_OUT.WAV'");
//     }

//     err = save_audio_content("Vui lòng đặt vân tay lên lại thiết bị để xác nhận", "/sdcard/F_2.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'F_2.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'F_2.WAV'");
//     }

//     err = save_audio_content("Vui lòng quét thẻ để đăng ký   ", "/sdcard/CARD.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'CARD.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'CARD.WAV'");
//     }

//     err = save_audio_content("Đang tiến hành đăng kí, vui lòng đợi", "/sdcard/PROCESS.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'PROCESS.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'PROCESS.WAV'");
//     }

//     err = save_audio_content("Đăng ký thành công", "/sdcard/SUCCESS.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'SUCCESS.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'SUCCESS.WAV'");
//     }

//     err = save_audio_content("Đăng kí thất bại", "/sdcard/FAIL.WAV");
//     if (err != ESP_OK)
//     {
//         ESP_LOGE("MAIN", "Failed to save audio content for 'FAIL.WAV'");
//     }
//     else
//     {
//         ESP_LOGI("MAIN", "Audio content saved successfully for 'FAIL.WAV'");
//     }
//     SDcard_list("/sdcard");
// }

#include "app.h"
#include "Prompt.h"
#include "SDcard.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

void app_main(void)
{
    // 1. Khởi tạo các module cơ sở (WiFi, SD Card, etc...)
    app_init();

    // 2. Đợi mạng ổn định
    vTaskDelay(pdMS_TO_TICKS(10000));

    // 3. TẢI VÀ GHI ĐÈ AUDIO TIẾNG ANH
    // TRUYỀN 'true' ĐỂ ÉP GHI ĐÈ FILE TIẾNG VIỆT CŨ TRÊN THẺ NHỚ
    esp_err_t err = init_and_download_english_prompts(true);

    if (err != ESP_OK)
    {
        ESP_LOGE("MAIN", "Có lỗi xảy ra trong quá trình tải một số file Audio!");
    }
    else
    {
        ESP_LOGI("MAIN", "Toàn bộ file Audio Tiếng Anh đã sẵn sàng trên thẻ SD!");
    }

    // 4. In danh sách file trên SD Card ra để kiểm tra
    SDcard_list("/sdcard");

    // Các task logic chấm công của bạn tiếp tục ở đây...
}

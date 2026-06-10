// #include <stdio.h>
#include "app.h"
#include "task_manager.h"
#include "Prompt.h"
#include "SDcard.h"

void app_main(void)
{

    // task_manager();
    app_init();
    // // printf("abc\n");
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
}

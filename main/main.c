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

// #include <stdio.h>
// #include <string.h>
// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"
// #include "esp_log.h"
// #include "esp_wifi.h"
// #include "nvs_flash.h"
// #include "esp_http_client.h"
// #include "cJSON.h"
// #include "wifi_manager.h"
// #include "http_client.h"
// #include "esp_crt_bundle.h"

// extern void connect_wifi_cua_ban(void);

// static const char *TAG = "MAIN_TEST";

// // ======================================================================
// // TASK 1: Đẩy dữ liệu chấm công lên Firebase (Giao tiếp chiều lên)
// // ======================================================================
// void test_post_du_lieu_cham_cong()
// {
//     ESP_LOGI(TAG, "=== TEST ĐẨY DỮ LIỆU LÊN FIREBASE ===");

//     // 1. Dùng cJSON tạo ra chuỗi data (Ví dụ: Một nhân viên vừa quét thẻ)
//     cJSON *root = cJSON_CreateObject();
//     cJSON_AddStringToObject(root, "uid", "NV_007");
//     cJSON_AddStringToObject(root, "name", "Tran Van James Bond");
//     // Dùng {".sv": "timestamp"} để Firebase tự điền giờ hệ thống
//     cJSON *time_obj = cJSON_CreateObject();
//     cJSON_AddStringToObject(time_obj, ".sv", "timestamp");
//     cJSON_AddItemToObject(root, "timestamp", time_obj);

//     char *json_string = cJSON_PrintUnformatted(root);
//     cJSON_Delete(root);

//     // 2. GỌI HÀM POST để đẩy lên nhánh "cham_cong_logs"
//     char response[256];
//     char path_firebase[100];
//     uint8_t mac[6];

//     esp_wifi_get_mac(WIFI_IF_STA, mac);

//     // 3. Nối chuỗi để tạo đường dẫn: devices_data/MÃ_MAC/logs
//     // %02X giúp in ra chữ in hoa, ví dụ: 30AEA4070D64
//     sprintf(path_firebase, "devices_data/%02X%02X%02X%02X%02X%02X/logs",
//             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

//     ESP_LOGI(TAG, "Đang đẩy lên đường dẫn: %s", path_firebase);

//     esp_err_t err = firebase_client_post(path_firebase, json_string, response, sizeof(response));
//     if (err == ESP_OK)
//     {
//         ESP_LOGI(TAG, "Đã đẩy thành công! Kết quả Firebase trả về: %s", response);
//     }
//     else
//     {
//         ESP_LOGE(TAG, "Lỗi khi đẩy dữ liệu!");
//     }

//     free(json_string);
// }

// esp_err_t stream_event_handler(esp_http_client_event_t *evt)
// {
//     if (evt->event_id == HTTP_EVENT_ON_DATA)
//     {
//         if (evt->data_len > 0)
//         {
//             char *data_str = strndup((char *)evt->data, evt->data_len);

//             if (strstr(data_str, "MO_CUA") != NULL)
//             {
//                 ESP_LOGE(TAG, ">>> TÍT TÍT: CỬA ĐÃ MỞ! <<<");

//                 // --- ĐOẠN CODE XÓA LỆNH MỚI THÊM VÀO ---
//                 // Sau khi mở cửa xong, bắn chuỗi rỗng "" lên để xóa lệnh cũ
//                 char response[256];
//                 firebase_client_post("lenh_bang_dieu_khien", "\"\"", response, sizeof(response));
//                 ESP_LOGW(TAG, "Đã xóa lệnh trên Firebase để tránh bị lặp!");
//                 // ----------------------------------------
//             }

//             free(data_str);
//         }
//     }
//     return ESP_OK;
// }

// void stream_task(void *pvParameters)
// {
//     ESP_LOGI(TAG, "=== BẮT ĐẦU NGHE LỆNH TỪ FIREBASE ===");

//     const char *stream_url = "https://hello-cd86c-default-rtdb.asia-southeast1.firebasedatabase.app/lenh_bang_dieu_khien.json";

//     esp_http_client_config_t config = {
//         .url = stream_url,
//         .event_handler = stream_event_handler,
//         .timeout_ms = 0,
//         .crt_bundle_attach = esp_crt_bundle_attach,
//         .skip_cert_common_name_check = true,
//         .keep_alive_enable = true,
//         .keep_alive_idle = 30,
//         .keep_alive_interval = 5,
//         .keep_alive_count = 3,
//     };

//     while (1)
//     {
//         esp_http_client_handle_t client = esp_http_client_init(&config);

//         esp_http_client_set_header(client, "Accept", "text/event-stream");

//         esp_err_t err = esp_http_client_perform(client);

//         if (err != ESP_OK)
//         {
//             ESP_LOGE(TAG, "Stream bị đứt, đang thử kết nối lại...");
//         }
//         esp_http_client_cleanup(client);

//         vTaskDelay(pdMS_TO_TICKS(3000));
//     }
// }

// // ======================================================================
// // HÀM MAIN CHÍNH
// // ======================================================================
// void app_main(void)
// {
//     // 1. Khởi tạo NVS cơ bản của hệ thống
//     esp_err_t err = nvs_flash_init();
//     if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND)
//     {
//         ESP_ERROR_CHECK(nvs_flash_erase());
//         err = nvs_flash_init();
//     }
//     ESP_ERROR_CHECK(err);
//     wifi_manager_init();
//     wifi_manager_retain();

//     uint8_t mac[6];
//     esp_wifi_get_mac(WIFI_IF_STA, mac);
//     ESP_LOGE("LAY_MA_MAC", ">>> MÃ MAC CỦA CON ESP32 LÀ: %02X%02X%02X%02X%02X%02X <<<",
//              mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

//     http_client_update_url("https://hello-cd86c-default-rtdb.asia-southeast1.firebasedatabase.app");

//     http_client_init();
//     vTaskDelay(pdMS_TO_TICKS(5000));
//     test_post_du_lieu_cham_cong();

//     xTaskCreate(&stream_task, "stream_task", 8192, NULL, 5, NULL);
// }
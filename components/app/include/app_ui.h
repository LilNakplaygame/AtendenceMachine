#ifndef APP_UI_H
#define APP_UI_H

#include <stdint.h>
#include <stdbool.h>
#include "bsp_data_spi_bus.h" // Chứa định nghĩa IMAGE và GIF_name

typedef enum
{
    UI_EVT_BOOTING,        // Màn hình khởi động hệ thống
    UI_EVT_IDLE,           // Trạng thái chờ: Hiện đồng hồ
    UI_EVT_SLEEP,          // Trạng thái ngủ: Tắt màn hình
    UI_EVT_ACCESS_GRANTED, // Điểm danh đúng
    // AC.WAV
    UI_EVT_ACCESS_DENIED, // Điểm danh sai/Lạ
    // TU_CHOI.WAV
    UI_EVT_ENROLL_START, // Bắt đầu thêm người
    // DK.WAV
    UI_EVT_ENROLL_STEP_1, // Hướng dẫn đặt tay 1
    // F_1.WAV
    UI_EVT_ENROLL_STEP_REMOVE, // Hướng dẫn nhấc tay
    // F_OUT.WAV
    UI_EVT_ENROLL_STEP_2, // Hướng dẫn đặt tay 2
    // F_2.WAV
    UI_EVT_ENROLL_CARD, // Hướng dẫn quẹt thẻ
    // CARD.WAV
    UI_EVT_ENROLL_PROCESSING, // Đang xử lý (Chờ AS608 ghép vân tay)
    // PROCESS.WAV
    UI_EVT_ENROLL_SUCCESS, // Thêm thành công
    // SUCCESS.WAV
    UI_EVT_ENROLL_FAIL, // Thêm thất bại
    // FAIL.WAV
    UI_EVT_WEB_ON,  // Bật Web Server
    UI_EVT_WEB_OFF, // Tắt Web Server
    UI_EVT_WIFI_CONNECTING,
    UI_EVT_WIFI_CONNECTED,
    UI_EVT_WIFI_STATE_CHANGED,
    UI_EVT_WIFI_FAILED,
    UI_EVT_LOW_BATTERY_WARNING
} ui_event_t;

typedef struct
{
    ui_event_t event;
    char user_id[16];
    char user_name[32];
    char msg[32];
} ui_cmd_t;

void app_ui_init(void);

void app_ui_send_event(ui_event_t event, const char *user_name, const char *user_id, const char *msg);

bool app_ui_is_audio_playing(void);
void app_ui_wait_for_audio_finish(uint32_t max_wait_ms);
void app_ui_stop_audio(void);

#endif // APP_UI_H
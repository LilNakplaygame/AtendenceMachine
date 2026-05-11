#include "time_sync.h"
#include "esp_sntp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

// Gọi các thư viện và biến ngoại vi vào
#include "sync_service.h" // Để gọi hàm sync_service_mark_reliable()
#include "app_defs.h"     // Để lấy struct log_msg_t

static const char *TAG = "TIME_SYNC";

// Kéo hàng đợi của task_logging từ app.c sang
extern QueueHandle_t q_logging;

/* --- HÀM CALLBACK CỦA HỆ THỐNG SNTP --- */
// Hàm này được ESP-IDF tự động gọi ngầm khi lấy được giờ chuẩn từ Internet
void time_sync_notification_cb(struct timeval *tv)
{
    ESP_LOGI(TAG, "SNTP Callback: Đã lấy được giờ chuẩn quốc tế!");

    // ========================================================
    // BƯỚC 1: BÁO CHO QUẢN LÝ ĐỒNG BỘ (sync_service.c)
    // ========================================================
    // Gọi hàm này để lưu giờ vào NVS và "Nhả" Semaphore đánh thức sync_worker_task
    sync_service_mark_reliable(tv->tv_sec);

    // ========================================================
    // BƯỚC 2: RA LỆNH CHO THỦ KHO (task_logging) ĐỒNG BỘ THẺ NHỚ
    // ========================================================
    if (q_logging != NULL)
    {
        log_msg_t cmd_msg;
        memset(&cmd_msg, 0, sizeof(log_msg_t)); // Xóa sạch rác bộ nhớ

        // Đánh dấu cờ này là LỆNH, không phải DATA người dùng quẹt thẻ
        cmd_msg.is_cmd_sync_offline = true;

        // Bắn vào Queue (Do hàm callback chạy ở LwIP Task, ta dùng delay = 0)
        if (xQueueSend(q_logging, &cmd_msg, 0) == pdPASS)
        {
            ESP_LOGI(TAG, "Đã gửi lệnh đồng bộ Offline cho Task Logging.");
        }
        else
        {
            ESP_LOGW(TAG, "Hàng đợi q_logging đang đầy, không thể gửi lệnh đồng bộ!");
        }
    }
}

/* --- HÀM KHỞI TẠO SNTP --- */
void time_sync_init(void)
{
    ESP_LOGI(TAG, "Initializing SNTP...");
    setenv("TZ", "UTC-7", 1);
    tzset();
    // Nếu sntp đang chạy thì tắt đi để cấu hình lại (tránh lỗi crash khi khởi tạo 2 lần)
    if (esp_sntp_enabled())
    {
        esp_sntp_stop();
    }

    sntp_setoperatingmode(SNTP_OPMODE_POLL);

    // Cấu hình 3 server dự phòng (Best practice)
    sntp_setservername(0, "pool.ntp.org");
    sntp_setservername(1, "time.google.com");
    sntp_setservername(2, "time.windows.com");

    // Đăng ký Callback
    sntp_set_time_sync_notification_cb(time_sync_notification_cb);

    // Bắt đầu chạy ngầm
    sntp_init();
}
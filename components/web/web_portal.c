#include "web_portal.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"

#include "wifi_manager.h"
#include "http_server.h"
#include "app_mdns.h"

static const char *TAG = "WEB_PORTAL";

#define WEB_TIMEOUT_MINUTES 5
#define WEB_TIMEOUT_US (WEB_TIMEOUT_MINUTES * 60ULL * 1000000ULL)

// Đã tắt DEV_MODE để test thực tế tính năng 5 phút tự sập SoftAP
#define IS_DEV_MODE 0

// Biến này giờ chỉ còn mang ý nghĩa: "Sóng SoftAP khẩn cấp có đang mở hay không?"
static bool s_ap_is_open = false;
static esp_timer_handle_t s_timeout_timer = NULL;

static void stop_portal_internal(void)
{
    ESP_LOGW(TAG, "⏱️ Đang đóng sóng SoftAP khẩn cấp...");
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READWRITE, &h) == ESP_OK)
    {
        nvs_set_u8(h, "web_mode", 0);
        nvs_commit(h);
        nvs_close(h);
    }

    // ❌ XÓA DÒNG NÀY: Tuyệt đối không gọi stop_webserver() nữa!
    // stop_webserver();

    // ✅ CHỈ GỌI DÒNG NÀY: Để đánh sập sóng SoftAP, giảm tải cho chip
    wifi_manager_release();

    s_ap_is_open = false;
    ESP_LOGI(TAG, "✅ Đã đóng SoftAP cứu hộ. Web Server vẫn đang chạy ngầm trên mạng xưởng.");
}

static void timeout_callback(void *arg)
{
    if (!s_ap_is_open)
        return;

#if IS_DEV_MODE
    ESP_LOGI(TAG, "[DEV_MODE] Bỏ qua Timeout, gia hạn thêm...");
    esp_timer_start_once(s_timeout_timer, WEB_TIMEOUT_US);
    return;
#endif

    ESP_LOGW(TAG, "⏰ Hết %d phút cấu hình! Tự động đánh sập SoftAP.", WEB_TIMEOUT_MINUTES);
    stop_portal_internal();
}

// 🌐 1. INIT: ĐƯỢC GỌI LÚC BOOT MÁY -> MỞ WEB 24/7
esp_err_t web_portal_init(void)
{
    if (s_timeout_timer != NULL)
    {
        ESP_LOGW(TAG, "web_portal_init called twice, ignoring.");
        return ESP_OK;
    }

    // 🚀 BẬT WEB SERVER CHẠY XUYÊN SUỐT NGAY TỪ ĐẦU
    esp_err_t err_web = start_webserver();
    if (err_web != ESP_OK)
    {
        ESP_LOGE(TAG, "Lỗi không thể khởi động Web Server ngầm (%s)", esp_err_to_name(err_web));
    }
    else
    {
        app_mdns_advertise_web(80);
        ESP_LOGI(TAG, "🌐 Web Server nội bộ đã chạy 24/7 thành công!");
    }

    // Chuẩn bị sẵn cái đồng hồ đếm ngược 5 phút (Nhưng chưa cho chạy)
    const esp_timer_create_args_t targs = {
        .callback = timeout_callback,
        .arg = NULL,
        .name = "portal_timeout",
        .skip_unhandled_events = true};

    esp_err_t err = esp_timer_create(&targs, &s_timeout_timer);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to create timer: %s", esp_err_to_name(err));
        return err;
    }

    return ESP_OK;
}

// 📡 2. OPEN: ĐƯỢC GỌI KHI BẤM GIỮ NÚT 3S -> CHỈ BẬT SOFTAP
esp_err_t web_portal_open(void)
{
    if (s_ap_is_open)
    {
        web_portal_kick(); // Nếu đang bật rồi thì gia hạn thêm 5 phút
        return ESP_OK;
    }

    ESP_LOGI(TAG, "🚨 Bật sóng Wi-Fi khẩn cấp (SoftAP)...");

    // Ép chip bung chế độ APSTA để phát Wi-Fi
    wifi_manager_retain();

    s_ap_is_open = true;
    web_portal_kick(); // Kích hoạt đếm ngược 5 phút

    ESP_LOGI(TAG, ">>> SOFTAP OPEN SUCCESS <<<");
    return ESP_OK;
}

// 📡 3. CLOSE: ĐƯỢC GỌI KHI MUỐN TẮT ÉP SOFTAP SỚM
esp_err_t web_portal_close(void)
{
    if (!s_ap_is_open)
    {
        ESP_LOGW(TAG, "SoftAP đang không bật.");
        return ESP_ERR_INVALID_STATE;
    }

    if (s_timeout_timer)
    {
        esp_timer_stop(s_timeout_timer);
    }

    stop_portal_internal();
    return ESP_OK;
}

void web_portal_kick(void)
{
    if (!s_ap_is_open || s_timeout_timer == NULL)
        return;

    esp_timer_stop(s_timeout_timer);
    esp_timer_start_once(s_timeout_timer, WEB_TIMEOUT_US);
    ESP_LOGD(TAG, "Gia hạn thêm 5 phút cho SoftAP.");
}

bool web_portal_is_open(void)
{
    return s_ap_is_open;
}
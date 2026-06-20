#include "web_auth.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "WEB_AUTH";

#define NVS_NAMESPACE "web_auth"
#define NVS_KEY_PASS "password"

// Chuỗi Token bí mật ngẫu nhiên đại diện cho phiên đăng nhập thành công
// Sếp có thể đổi chuỗi này thành bất kỳ cái gì bồ thích
#define AUTH_SESSION_TOKEN "Session_Admin_Su_Preme_2026"

static char s_password[WEB_AUTH_MAX_PASS_LEN + 1] = WEB_AUTH_DEFAULT_PASS;

// 🛑 1. HÀM ĐÁ RA NGOÀI (Không dùng hộp thoại Basic Auth nữa)
// Trình duyệt nhận được mã 401 này (hoặc 302) sẽ hiểu là chưa đăng nhập,
// Frontend JS của bồ sẽ tự động chuyển hướng sếp về trang login.html có 1 ô password.
static void send_unauthorized(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    // Tuyệt đối KHÔNG gửi header "WWW-Authenticate" ở đây để chặn cái popup đáng ghét của trình duyệt!
    httpd_resp_sendstr(req, "Chưa đăng nhập! Vui lòng vào trang /login.html");
}

static esp_err_t nvs_operation(bool write, const char *value)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK)
        return err;

    if (write)
    {
        err = nvs_set_str(nvs, NVS_KEY_PASS, value);
        if (err == ESP_OK)
            err = nvs_commit(nvs);
    }
    else
    {
        size_t len = sizeof(s_password);
        err = nvs_get_str(nvs, NVS_KEY_PASS, s_password, &len);
    }
    nvs_close(nvs);
    return err;
}

esp_err_t web_auth_init(void)
{
    memset(s_password, 0, sizeof(s_password));
    strncpy(s_password, WEB_AUTH_DEFAULT_PASS, WEB_AUTH_MAX_PASS_LEN);

    esp_err_t err = nvs_operation(false, NULL);
    if (err == ESP_ERR_NVS_NOT_FOUND)
    {
        return web_auth_change_password(WEB_AUTH_DEFAULT_PASS, WEB_AUTH_DEFAULT_PASS);
    }
    return err;
}

// 🛡️ 2. HÀM KIỂM TRA QUYỀN VÀO WEB (Chạy ngầm ở mọi bộ lọc trang)
bool web_auth_check(httpd_req_t *req)
{
    // Bỏ qua kiểm tra bảo mật nếu sếp đang cố vào chính trang login hoặc gọi API đăng nhập
    if (strcmp(req->uri, "/login.html") == 0 || strcmp(req->uri, "/api/login") == 0)
    {
        return true;
    }

    char cookie_hdr[256] = {0};
    // Đọc Cookie từ trình duyệt gửi lên
    if (httpd_req_get_hdr_value_str(req, "Cookie", cookie_hdr, sizeof(cookie_hdr)) == ESP_OK)
    {
        // Kiểm tra xem trong đống Cookie có chứa cái Chìa khóa bí mật của mình không
        if (strstr(cookie_hdr, AUTH_SESSION_TOKEN) != NULL)
        {
            return true; // Có chìa khóa -> Hợp lệ, cho vào xem Web!
        }
    }

    ESP_LOGW(TAG, "Từ chối truy cập: Không tìm thấy Cookie hợp lệ.");
    send_unauthorized(req);
    return false;
}

// 🔑 3. API ĐỂ TRANG LOGIN GỌI XUỐNG KHI SẾP BẤM "ĐẦNG NHẬP"
// Hàm này bồ sẽ gọi trong file `web_portal.c` khi nhận request POST từ ô Password duy nhất của bồ
esp_err_t web_auth_handle_login(httpd_req_t *req, const char *input_pass)
{
    if (strcmp(input_pass, s_password) == 0)
    {
        ESP_LOGI(TAG, "🎉 Mật khẩu đúng! Cấp Cookie cho trình duyệt.");

        // Tạo chuỗi Cookie găm vào trình duyệt sếp: session=Session_Admin_Su_Preme_2026; Path=/; Max-Age=3600 (Sống trong 1 tiếng)
        char cookie_str[128];
        snprintf(cookie_str, sizeof(cookie_str), "session=%s; Path=/; Max-Age=3600", AUTH_SESSION_TOKEN);

        httpd_resp_set_status(req, "200 OK");
        httpd_resp_set_hdr(req, "Set-Cookie", cookie_str);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"status\":\"success\",\"message\":\"Đăng nhập thành công!\"}");
        return ESP_OK;
    }

    ESP_LOGW(TAG, "Đăng nhập thất bại: Sai mật khẩu.");
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"Sai mật khẩu rồi sếp ơi!\"}");
    return ESP_FAIL;
}

esp_err_t web_auth_change_password(const char *old_pass, const char *new_pass)
{
    if (!old_pass || !new_pass)
        return ESP_ERR_INVALID_ARG;
    if (strcmp(old_pass, s_password) != 0)
        return ESP_ERR_INVALID_ARG;

    size_t len = strlen(new_pass);
    if (len == 0 || len > WEB_AUTH_MAX_PASS_LEN)
        return ESP_ERR_INVALID_SIZE;

    memset(s_password, 0, sizeof(s_password));
    strncpy(s_password, new_pass, WEB_AUTH_MAX_PASS_LEN);

    return nvs_operation(true, s_password);
}

const char *web_auth_get_password(void) { return s_password; }
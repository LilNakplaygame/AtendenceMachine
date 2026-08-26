#include "http_server.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "esp_log.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "lwip/sockets.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include <sys/param.h>
#include <time.h>
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_chip_info.h"

#include "app.h"
#include "wifi_manager.h"
#include "web_auth.h"
#include "sync_service.h"
#include "web_portal.h"
#include "http_client.h"
#include "app_mdns.h"
#include "Sheet.h"
#include "audio.h"
#define IP_LOCK_TIMEOUT_SEC 300
#define MAX_JSON_BODY_SIZE 4096

static const char *TAG = "HTTP_SERVER";
httpd_handle_t s_server = NULL;

extern int app_get_boot_count();
extern const char *app_get_last_crash_reason();
extern const char *app_get_last_step();
extern void app_trigger_web_close(void);

volatile bool s_is_debugging = false;

extern const uint8_t wifi_manager_html_start[] asm("_binary_wifi_manager_html_start");
extern const uint8_t wifi_manager_html_end[] asm("_binary_wifi_manager_html_end");
extern const uint8_t members_html_start[] asm("_binary_members_html_start");
extern const uint8_t members_html_end[] asm("_binary_members_html_end");
extern const uint8_t style_css_start[] asm("_binary_style_css_start");
extern const uint8_t style_css_end[] asm("_binary_style_css_end");
extern const uint8_t favicon_icon_start[] asm("_binary_favicon_ico_start");
extern const uint8_t favicon_icon_end[] asm("_binary_favicon_ico_end");
extern const uint8_t settings_html_start[] asm("_binary_settings_html_start");
extern const uint8_t settings_html_end[] asm("_binary_settings_html_end");
extern const uint8_t debug_html_start[] asm("_binary_debug_html_start");
extern const uint8_t debug_html_end[] asm("_binary_debug_html_end");
extern const uint8_t common_js_start[] asm("_binary_common_js_start");
extern const uint8_t common_js_end[] asm("_binary_common_js_end");
extern const uint8_t login_html_start[] asm("_binary_login_html_start");
extern const uint8_t login_html_end[] asm("_binary_login_html_end");

static uint32_t s_active_ip = 0;
static int64_t s_active_ts = 0;

static bool is_operator_allowed(httpd_req_t *req)
{
    int sock = httpd_req_to_sockfd(req);
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);

    if (getpeername(sock, (struct sockaddr *)&addr, &addr_len) < 0)
    {
        return false;
    }

    uint32_t client_ip = addr.sin_addr.s_addr;
    int64_t now_s = esp_timer_get_time() / 1000000;

    if (s_active_ip != 0 && (now_s - s_active_ts) > IP_LOCK_TIMEOUT_SEC)
    {
        s_active_ip = 0;
    }

    if (s_active_ip == 0)
    {
        s_active_ip = client_ip;
        s_active_ts = now_s;
        ESP_LOGI(TAG, "Operator locked to IP: 0x%08X", (unsigned)client_ip);
        return true;
    }

    if (client_ip == s_active_ip)
    {
        s_active_ts = now_s;
        return true;
    }

    return false;
}

static esp_err_t check_permissions(httpd_req_t *req, bool need_operator)
{
    web_portal_kick();

    if (!web_auth_check(req))
    {
        return ESP_FAIL;
    }

    if (need_operator)
    {
        if (!is_operator_allowed(req))
        {
            httpd_resp_set_status(req, "403 Forbidden");
            httpd_resp_set_type(req, "application/json");
            httpd_resp_sendstr(req, "{\"status\":\"fail\",\"message\":\"another_operator_active\"}");
            return ESP_FAIL;
        }
    }
    return ESP_OK;
}

static void set_no_cache(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");
}

static esp_err_t http_get_json_body(httpd_req_t *req, cJSON **root)
{
    size_t total = req->content_len;

    if (total == 0 || total > MAX_JSON_BODY_SIZE)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid content length");
        return ESP_FAIL;
    }

    char *buf = malloc(total + 1);
    if (!buf)
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory allocation failed");
        return ESP_ERR_NO_MEM;
    }

    int received = 0;
    while (received < total)
    {
        int ret = httpd_req_recv(req, buf + received, total - received);
        if (ret == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (ret <= 0)
        {
            free(buf);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Receive failed");
            return ESP_FAIL;
        }
        received += ret;
    }
    buf[total] = '\0';

    *root = cJSON_Parse(buf);
    free(buf);

    if (*root == NULL)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON format");
        return ESP_FAIL;
    }

    return ESP_OK;
}

/**
 * @brief Đọc và bỏ qua body (để làm sạch socket)
 */
static void http_drain_body(httpd_req_t *req)
{
    char dump[128];
    int remaining = req->content_len;
    while (remaining > 0)
    {
        int ret = httpd_req_recv(req, dump, (remaining > sizeof(dump)) ? sizeof(dump) : remaining);
        if (ret <= 0 && ret != HTTPD_SOCK_ERR_TIMEOUT)
            break;
        if (ret > 0)
            remaining -= ret;
    }
}

static esp_err_t send_json_status(httpd_req_t *req, bool success, const char *msg)
{
    httpd_resp_set_type(req, "application/json");
    char resp[128];
    if (msg)
    {
        snprintf(resp, sizeof(resp), "{\"status\":\"%s\",\"message\":\"%s\"}", success ? "success" : "fail", msg);
    }
    else
    {
        snprintf(resp, sizeof(resp), "{\"status\":\"%s\"}", success ? "success" : "fail");
    }
    return httpd_resp_sendstr(req, resp);
}

static int hex2int(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static void url_decode(char *dst, const char *src)
{
    while (*src)
    {
        if (*src == '+')
        {
            *dst++ = ' ';
            src++;
        }
        else if (*src == '%' && isxdigit((int)src[1]) && isxdigit((int)src[2]))
        {
            int val = (hex2int(src[1]) << 4) | hex2int(src[2]);
            *dst++ = (char)val;
            src += 3;
        }
        else
        {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static bool form_get_value(const char *body, const char *key, char *out, size_t out_len)
{
    size_t keylen = strlen(key);
    const char *p = body;
    while (p && *p)
    {
        char *amp = strchr(p, '&');
        size_t seg_len = amp ? (size_t)(amp - p) : strlen(p);
        if (seg_len >= keylen + 1 && strncmp(p, key, keylen) == 0 && p[keylen] == '=')
        {
            size_t vlen = seg_len - keylen - 1;
            if (vlen >= out_len)
                vlen = out_len - 1;
            char *tmp = malloc(vlen + 1);
            if (tmp)
            {
                memcpy(tmp, p + keylen + 1, vlen);
                tmp[vlen] = 0;
                url_decode(out, tmp);
                free(tmp);
            }
            return true;
        }
        p = amp ? amp + 1 : NULL;
    }
    return false;
}

static esp_err_t root_handler(httpd_req_t *req)
{
    // Không cần check quyền ở trang login
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)login_html_start, login_html_end - login_html_start);
}

static esp_err_t index_html_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)members_html_start, members_html_end - members_html_start);
}

static esp_err_t api_login_handler(httpd_req_t *req)
{
    // BẤT CỨ AI CỐ GẮNG ĐĂNG NHẬP CŨNG ĐƯỢC RESET TIMER 5 PHÚT
    web_portal_kick();

    char buf[128];
    int ret, remaining = req->content_len;

    if (remaining >= sizeof(buf))
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Payload too large");
        return ESP_FAIL;
    }

    if ((ret = httpd_req_recv(req, buf, remaining)) <= 0)
    {
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    char password[128] = {0};
    if (form_get_value(buf, "password", password, sizeof(password)))
    {
        return web_auth_handle_login(req, password);
    }

    return send_json_status(req, false, "Missing password");
}

static esp_err_t api_logout_handler(httpd_req_t *req)
{
    // Xóa cookie của trình duyệt
    httpd_resp_set_hdr(req, "Set-Cookie", "session=; Path=/; Max-Age=0; HttpOnly");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"success\"}");

    // KHI NGƯỜI DÙNG BẤM LOGOUT HOẶC ĐỂ TREO MÁY BỊ FRONTEND AUTO-LOGOUT
    // -> Ép ESP32 đóng luôn Web Server, màn hình quay về chế độ chấm công ngay lập tức!
    ESP_LOGI(TAG, "Nhan yeu cau Logout. Dong he thong Web!");
    app_trigger_web_close();

    return ESP_OK;
}

static esp_err_t css_handler(httpd_req_t *req)
{
    web_portal_kick();
    httpd_resp_set_type(req, "text/css");
    return httpd_resp_send(req, (const char *)style_css_start, style_css_end - style_css_start);
}

// GET /favicon.ico
static esp_err_t favicon_handler(httpd_req_t *req)
{
    web_portal_kick();
    httpd_resp_set_type(req, "image/x-icon");
    return httpd_resp_send(req, (const char *)favicon_icon_start, favicon_icon_end - favicon_icon_start);
}

static esp_err_t common_js_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/javascript");

    const size_t common_js_size = strlen((const char *)common_js_start);

    httpd_resp_send(req, (const char *)common_js_start, common_js_size);
    return ESP_OK;
}

static esp_err_t wifi_manager_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;
    set_no_cache(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)wifi_manager_html_start, wifi_manager_html_end - wifi_manager_html_start);
}

// GET /settings
static esp_err_t settings_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK; // Settings cần quyền operator
    set_no_cache(req);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)settings_html_start, settings_html_end - settings_html_start);
}

// GET /getSsid
static esp_err_t get_ssid_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;
    set_no_cache(req);
    char ssid[64] = {0};
    wifi_manager_get_ssid(ssid, sizeof(ssid));
    if (!ssid[0])
        strcpy(ssid, "None");
    return httpd_resp_sendstr(req, ssid);
}

static esp_err_t scan_trigger_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json");

    // Gọi API quét ngầm mới
    esp_err_t err = wifi_manager_trigger_scan();

    if (err == ESP_OK)
    {
        return httpd_resp_sendstr(req, "{\"status\":\"started\"}");
    }
    else
    {
        return httpd_resp_sendstr(req, "{\"status\":\"busy\"}");
    }
}

// 2. HANDLER LẤY KẾT QUẢ: Xử lý GET /wifi_manager/scan_results
static esp_err_t scan_results_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json");

    // Gọi API lấy kết quả JSON
    char *json = wifi_manager_get_results();

    if (json)
    {
        esp_err_t ret = httpd_resp_sendstr(req, json);
        free(json); // Nhớ free RAM do hàm get_results đã strdup
        return ret;
    }
    else
    {
        return httpd_resp_sendstr(req, "{\"status\":\"waiting\"}");
    }
}

static esp_err_t cfgwifi_handler(httpd_req_t *req)
{
    // 1. Kiểm tra quyền
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    // 2. Đọc dữ liệu JSON từ Web gửi xuống
    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    char ssid[64] = {0};
    char pass[64] = {0};

    // 3. Bóc tách SSID và Password từ JSON
    cJSON *item = cJSON_GetObjectItem(root, "ssid");
    if (cJSON_IsString(item) && item->valuestring != NULL)
    {
        strlcpy(ssid, item->valuestring, sizeof(ssid));
    }

    item = cJSON_GetObjectItem(root, "pass");
    if (cJSON_IsString(item) && item->valuestring != NULL)
    {
        strlcpy(pass, item->valuestring, sizeof(pass));
    }

    // Xóa JSON khỏi RAM
    cJSON_Delete(root);

    // 4. Kiểm tra xem có SSID không
    if (ssid[0] == '\0')
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing SSID");
    }

    // 5. TRẢ LỜI TRÌNH DUYỆT NGAY LẬP TỨC ĐỂ KHÔNG BỊ ĐƠ
    httpd_resp_set_type(req, "application/json");

    // BÍ THUẬT NẰM Ở ĐÂY: Ép trình duyệt đóng socket ngay sau khi nhận phản hồi
    // Để khi ESP32 ngắt mạng cũ chuyển sang mạng mới, trình duyệt không bị treo
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_sendstr(req, "{\"status\":\"ok\", \"message\":\"Connecting...\"}");

    // 6. SAU ĐÓ MỚI GỌI HÀM KẾT NỐI WI-FI (Chạy ngầm)
    esp_err_t err = wifi_manager_connect_new(ssid, pass);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi khi goi ham ket noi WiFi moi!");
    }

    return ESP_OK;
}

static esp_err_t members_add_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    // Khởi tạo struct mới và xóa sạch dữ liệu rác
    User_Sheet_Object_t new_user;
    memset(&new_user, 0, sizeof(User_Sheet_Object_t));
    new_user.is_active = true;
    cJSON *item;

    // 1. Map "id" -> user_id
    if ((item = cJSON_GetObjectItem(root, "id")) && cJSON_IsString(item))
        strncpy(new_user.user_id, item->valuestring, sizeof(new_user.user_id) - 1);

    // 2. Map "name" -> name
    if ((item = cJSON_GetObjectItem(root, "name")) && cJSON_IsString(item))
        strncpy(new_user.name, item->valuestring, sizeof(new_user.name) - 1);

    // 3. Map "class" hoặc "department" -> department
    if ((item = cJSON_GetObjectItem(root, "department")) && cJSON_IsString(item))
        strncpy(new_user.department, item->valuestring, sizeof(new_user.department) - 1);
    else if ((item = cJSON_GetObjectItem(root, "class")) && cJSON_IsString(item)) // Backward compatibility
        strncpy(new_user.department, item->valuestring, sizeof(new_user.department) - 1);

    // 4. Map "dob" -> birthday
    if ((item = cJSON_GetObjectItem(root, "dob")) && cJSON_IsString(item))
    {
        int year = 0, month = 0, day = 0;
        if (sscanf(item->valuestring, "%d-%d-%d", &year, &month, &day) == 3)
        {
            struct tm tm_info = {0};
            tm_info.tm_year = year - 1900;
            tm_info.tm_mon = month - 1;
            tm_info.tm_mday = day;
            new_user.birthday = mktime(&tm_info);
        }
    }

    // 5. Map "gender" -> is_male
    if ((item = cJSON_GetObjectItem(root, "gender")) && cJSON_IsString(item))
    {
        if (strcmp(item->valuestring, "Male") == 0 || strcmp(item->valuestring, "1") == 0)
            new_user.is_male = true;
        else
            new_user.is_male = false;
    }

    cJSON_Delete(root);

    if (new_user.user_id[0] == '\0')
    {
        return send_json_status(req, false, "missing_id");
    }

    User_Sheet_Object_t check_duplicate;
    memset(&check_duplicate, 0, sizeof(User_Sheet_Object_t));

    strlcpy(check_duplicate.user_id, new_user.user_id, sizeof(check_duplicate.user_id));
    check_duplicate.finger_uid = 0xFFFF;

    if (Sheet_Search(&check_duplicate) == ESP_OK)
    {
        ESP_LOGW("HTTP_SERVER", "Tu choi tao moi: User ID %s da ton tai!", new_user.user_id);

        return send_json_status(req, false, "id_exists");
    }
    // =================================================================

    // 6. Gán giá trị mặc định cho Vân tay và Thẻ RFID
    new_user.finger_uid = 0xFFFF;
    new_user.finger_uid_2 = 0xFFFF; // <--- THÊM DÒNG NÀY
    memset(new_user.card_uid, 0, sizeof(new_user.card_uid));

    esp_err_t err = Sheet_Enroll(&new_user);

    if (err == ESP_OK)
    {
        ESP_LOGI("HTTP_SERVER", "Saved new member to SD Card successfully: %s", new_user.user_id);
        return send_json_status(req, true, NULL);
    }
    else
    {
        ESP_LOGE("HTTP_SERVER", "Failed to enroll user to SD card");
        return send_json_status(req, false, "sd_card_error");
    }
}

static esp_err_t members_list_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    if (httpd_resp_send_chunk(req, "[", 1) != ESP_OK)
        return ESP_FAIL;

    // Cấu hình Chunk: Mỗi lần đọc 5 người (Tốn khoảng 350 bytes RAM)
    const uint16_t CHUNK_SIZE = 5;
    User_Sheet_Object_t user_chunk[CHUNK_SIZE];
    uint16_t actual_count = 0;
    uint32_t current_index = 0;
    bool is_first = true;
    char chunk_buf[512];

    while (1)
    {
        // 1. GỌI THẺ SD: Chỉ lấy 5 người rồi nhả thẻ SD ra ngay lập tức!
        if (Sheet_List_GetChunk(current_index, CHUNK_SIZE, user_chunk, &actual_count) != ESP_OK)
        {
            break; // Lỗi đọc thẻ
        }

        if (actual_count == 0)
        {
            break; // Đã đọc đến cuối file, thoát vòng lặp
        }

        // 2. THẺ SD ĐÃ ĐƯỢC TỰ DO. Thoải mái xử lý dữ liệu và gửi Wi-Fi
        for (int i = 0; i < actual_count; i++)
        {
            // Dọn sạch chuỗi rác
            user_chunk[i].user_id[sizeof(user_chunk[i].user_id) - 1] = '\0';
            user_chunk[i].name[sizeof(user_chunk[i].name) - 1] = '\0';
            user_chunk[i].department[sizeof(user_chunk[i].department) - 1] = '\0';

            struct tm bd;
            time_t bday_time = (time_t)user_chunk[i].birthday;
            localtime_r(&bday_time, &bd);

            int len = snprintf(chunk_buf, sizeof(chunk_buf),
                               "%s{\"id\":\"%s\",\"name\":\"%s\",\"department\":\"%s\",\"dob\":\"%04d-%02d-%02d\",\"gender\":\"%s\",\"finger_uid\":%u,\"finger_uid_2\":%u,\"card_uid\":\"%s\",\"is_active\":%s}",
                               is_first ? "" : ",",
                               user_chunk[i].user_id, user_chunk[i].name, user_chunk[i].department,
                               bd.tm_year + 1900, bd.tm_mon + 1, bd.tm_mday,
                               user_chunk[i].is_male ? "Male" : "Female",
                               user_chunk[i].finger_uid,
                               user_chunk[i].finger_uid_2, // <--- THÊM BIẾN NÀY
                               user_chunk[i].card_uid,
                               user_chunk[i].is_active ? "true" : "false");

            httpd_resp_send_chunk(req, chunk_buf, len);
            is_first = false;
        }

        // Tăng index để vòng lặp sau lấy 5 người tiếp theo
        current_index += actual_count;

        vTaskDelay(pdMS_TO_TICKS(10));
    }

    httpd_resp_send_chunk(req, "]", 1);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t members_delete_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    char user_id[16] = {0};

    // Chỉ lấy đúng "id" từ Web gửi xuống
    cJSON *item = cJSON_GetObjectItem(root, "id");
    if (cJSON_IsString(item))
    {
        strlcpy(user_id, item->valuestring, sizeof(user_id));
    }

    if (user_id[0] == '\0')
    {
        cJSON_Delete(root);
        return send_json_status(req, false, "missing_args");
    }

    // Gọi hàm xóa phần cứng
    esp_err_t err = app_user_delete(user_id);

    cJSON_Delete(root);
    return send_json_status(req, err == ESP_OK, err == ESP_OK ? NULL : "delete_failed");
}

static esp_err_t members_delete_all_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);

    esp_err_t err = app_user_delete_all();

    return send_json_status(req, err == ESP_OK, err == ESP_OK ? NULL : "delete_all_failed");
}

static esp_err_t members_edit_handler(httpd_req_t *req)
{
    // 1. Kiểm tra phân quyền & chặn cache
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
    set_no_cache(req);

    // 2. Lấy dữ liệu JSON từ Web
    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    // 3. Kiểm tra bắt buộc phải có ID mới cho sửa
    cJSON *id_item = cJSON_GetObjectItem(root, "id");
    if (!cJSON_IsString(id_item) || id_item->valuestring[0] == '\0')
    {
        cJSON_Delete(root);
        return send_json_status(req, false, "missing_id");
    }

    // 4. Khởi tạo Struct chứa dữ liệu cập nhật
    User_Sheet_Object_t user_info;
    memset(&user_info, 0, sizeof(User_Sheet_Object_t));

    // Khởi tạo các giá trị mặc định cho phần cứng (Sẽ bị ghi đè bởi app_user_edit)
    user_info.finger_uid = 0xFFFF;

    // Copy ID (Dùng strlcpy cực an toàn)
    strlcpy(user_info.user_id, id_item->valuestring, sizeof(user_info.user_id));

    // 5. Trích xuất thông tin thay đổi (Tên, Phòng ban, NS, Giới tính)
    cJSON *item;
    if ((item = cJSON_GetObjectItem(root, "name")) && cJSON_IsString(item))
        strlcpy(user_info.name, item->valuestring, sizeof(user_info.name));

    // LƯU Ý: JSON phải truyền "department" thay vì "class"
    if ((item = cJSON_GetObjectItem(root, "department")) && cJSON_IsString(item))
        strlcpy(user_info.department, item->valuestring, sizeof(user_info.department));

    if ((item = cJSON_GetObjectItem(root, "dob")) && cJSON_IsString(item))
    {
        int year = 0, month = 0, day = 0;
        if (sscanf(item->valuestring, "%d-%d-%d", &year, &month, &day) == 3)
        {
            struct tm tm_info = {0};
            tm_info.tm_year = year - 1900;
            tm_info.tm_mon = month - 1;
            tm_info.tm_mday = day;
            user_info.birthday = mktime(&tm_info);
        }
    }

    if ((item = cJSON_GetObjectItem(root, "gender")) && cJSON_IsString(item))
    {
        user_info.is_male = (strcmp(item->valuestring, "Male") == 0 || strcmp(item->valuestring, "1") == 0);
    }

    if ((item = cJSON_GetObjectItem(root, "is_active")))
    {
        user_info.is_active = cJSON_IsTrue(item);
    }
    else
    {
        user_info.is_active = true;
    }

    bool req_clear_f1 = false, req_clear_f2 = false, req_clear_card = false;

    if ((item = cJSON_GetObjectItem(root, "clear_finger1")) && cJSON_IsTrue(item))
        req_clear_f1 = true;
    if ((item = cJSON_GetObjectItem(root, "clear_finger2")) && cJSON_IsTrue(item))
        req_clear_f2 = true;
    if ((item = cJSON_GetObjectItem(root, "clear_card")) && cJSON_IsTrue(item))
        req_clear_card = true;

    cJSON_Delete(root);
    esp_err_t err = app_user_edit(&user_info, req_clear_f1, req_clear_f2, req_clear_card);

    if (err == ESP_OK)
    {
        return send_json_status(req, true, NULL);
    }
    else if (err == ESP_ERR_NOT_FOUND)
    {
        return send_json_status(req, false, "user_not_found");
    }
    else
    {
        return send_json_status(req, false, "update_failed");
    }
}

static esp_err_t settings_change_password_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    cJSON *old_item = cJSON_GetObjectItem(root, "old");
    cJSON *new_item = cJSON_GetObjectItem(root, "new");

    esp_err_t err = ESP_FAIL;
    const char *msg = "invalid";

    if (cJSON_IsString(old_item) && old_item->valuestring != NULL &&
        cJSON_IsString(new_item) && new_item->valuestring != NULL)
    {
        err = web_auth_change_password(old_item->valuestring, new_item->valuestring);

        switch (err)
        {
        case ESP_OK:
            msg = NULL;
            break;
        case ESP_ERR_INVALID_ARG:
            msg = "wrong_old_pass";
            break;
        case ESP_ERR_INVALID_SIZE:
            msg = "invalid_len";
            break;
        default:
            msg = "nvs_error";
            break;
        }
    }
    else
    {
        msg = "missing_fields";
    }

    cJSON_Delete(root);

    return send_json_status(req, err == ESP_OK, msg);
}

static esp_err_t master_status_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    nvs_handle_t h;
    bool has_master = false;
    if (nvs_open("storage", NVS_READONLY, &h) == ESP_OK)
    {
        size_t len = 0;
        if (nvs_get_str(h, "master_card", NULL, &len) == ESP_OK && len > 1)
        {
            has_master = true;
        }
        nvs_close(h);
    }

    httpd_resp_set_type(req, "application/json");
    char resp[64];
    snprintf(resp, sizeof(resp), "{\"has_master\":%s}", has_master ? "true" : "false");
    return httpd_resp_sendstr(req, resp);
}

extern void app_trigger_enroll_master(void); // Khai báo hàm từ app.c

static esp_err_t enroll_master_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    app_trigger_enroll_master();
    return send_json_status(req, true, "Waiting for card");
}


static esp_err_t enroll_status_handler(httpd_req_t *req)
{
    set_no_cache(req);
    httpd_resp_set_type(req, "application/json");

    char msg_buf[64] = {0};

    // Gọi API từ app.c để lấy trạng thái và tin nhắn một cách an toàn (đã qua Mutex)
    int status = app_get_enroll_status(msg_buf, sizeof(msg_buf));

    char response[128];
    snprintf(response, sizeof(response), "{\"status\":%d, \"msg\":\"%s\"}", status, msg_buf);
    app_reset_enroll_status();
    // LƯU Ý: Ở code cũ bạn có logic reset status về 0 khi đọc xong 2 hoặc 3.
    // Nếu Frontend của bạn yêu cầu phải reset về 0, bạn cần tạo thêm 1 hàm app_reset_enroll_status()
    // bên file app.c để gọi ở đây. Nếu Frontend tự biết ngắt polling thì không cần.

    return httpd_resp_send(req, response, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t members_enroll_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);
    if (app_get_enroll_status(NULL, 0) == 1)
    {
        ESP_LOGW(TAG, "Từ chối Enroll: Cảm biến đang bận!");
        return send_json_status(req, false, "Hệ thống đang bận đăng ký cho người khác. Vui lòng chờ!");
    }

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    char student_id[32] = {0};
    char enroll_type[16] = {0};

    cJSON *item = cJSON_GetObjectItem(root, "id");
    if (cJSON_IsString(item) && item->valuestring != NULL)
    {
        strncpy(student_id, item->valuestring, sizeof(student_id) - 1);
    }

    item = cJSON_GetObjectItem(root, "type");
    if (cJSON_IsString(item) && item->valuestring != NULL)
    {
        strncpy(enroll_type, item->valuestring, sizeof(enroll_type) - 1);
    }

    cJSON_Delete(root);

    if (student_id[0] == '\0' || enroll_type[0] == '\0')
    {
        ESP_LOGE(TAG, "Missing id or type in enroll request");
        return send_json_status(req, false, "missing_arguments");
    }

    ESP_LOGI(TAG, "Web request enroll ngầm cho ID: %s, Type: %s", student_id, enroll_type);
    app_trigger_enroll_async(student_id, enroll_type);

    return send_json_status(req, true, "Đang khởi động cảm biến...");
}

static esp_err_t members_logs_list_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
    char json_buf[512]; // Cấp phát 512 bytes đủ chứa khoảng 30 tháng

    // Yêu cầu thư viện Sheet làm việc
    if (Sheet_GetLogFileList(json_buf, sizeof(json_buf)) == ESP_OK)
    {
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, json_buf);
    }
    else
    {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Loi doc the nho SD");
    }
    return ESP_OK;
}

static esp_err_t members_logs_delete_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    char filename[32] = {0};
    cJSON *item = cJSON_GetObjectItem(root, "filename");
    if (cJSON_IsString(item))
    {
        strlcpy(filename, item->valuestring, sizeof(filename));
    }

    if (filename[0] == '\0')
    {
        cJSON_Delete(root);
        return send_json_status(req, false, "missing_filename");
    }

    esp_err_t err = Sheet_DeleteLogFile(filename);

    cJSON_Delete(root);
    return send_json_status(req, err == ESP_OK, err == ESP_OK ? NULL : "delete_failed");
}

static esp_err_t members_logs_download_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
    char query[64];
    char filename[32] = {0};

    // 1. Cô tiếp tân kiểm tra URL (Bảo mật)
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK)
    {
        httpd_query_key_value(query, "file", filename, sizeof(filename));
    }

    if (strlen(filename) == 0 || strchr(filename, '/') != NULL)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Ten file khong hop le");
        return ESP_FAIL;
    }

    // 2. Cô tiếp tân nhờ Thủ Kho (Sheet.c) lấy file gửi đi
    return Sheet_StreamFileToHTTP(req, filename);
}

// ========================================================
// API 3: XEM DỮ LIỆU DẠNG BẢNG
// ========================================================
static esp_err_t members_logs_view_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
    char query[64];
    char filename[32] = {0};

    // 1. Kiểm tra bảo mật
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK)
    {
        httpd_query_key_value(query, "file", filename, sizeof(filename));
    }

    if (strlen(filename) == 0 || strchr(filename, '/') != NULL)
    {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Ten file khong hop le");
        return ESP_FAIL;
    }

    // 2. Nhờ Thủ kho  đọcvà parse JSON
    return Sheet_ViewLogAsJSON(req, filename);
}

static esp_err_t ping_handler(httpd_req_t *req)
{
    set_no_cache(req);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
}

static esp_err_t debug_get_handler(httpd_req_t *req)
{
    // Bật NVS ngay khi có người vào trang Debug
    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READWRITE, &my_handle) == ESP_OK)
    {
        nvs_set_u8(my_handle, "web_mode", 1);
        nvs_commit(my_handle);
        nvs_close(my_handle);
    }

    // THÊM 3 DÒNG NÀY ĐỂ XÓA CACHE TRÌNH DUYỆT
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");

    const size_t debug_html_size = (debug_html_end - debug_html_start);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, (const char *)debug_html_start, debug_html_size);
    return ESP_OK;
}

static esp_err_t ws_handler(httpd_req_t *req)
{
    if (req->method == HTTP_GET)
    {
        ESP_LOGI("WEB_CONSOLE", "Trình duyệt đã kết nối vào Terminal!");
        web_portal_kick();
        return ESP_OK;
    }

    httpd_ws_frame_t ws_pkt;
    uint8_t buf[64] = {0};
    memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
    ws_pkt.type = HTTPD_WS_TYPE_TEXT;
    ws_pkt.payload = buf;

    esp_err_t ret = httpd_ws_recv_frame(req, &ws_pkt, 63);
    if (ret != ESP_OK)
    {
        ESP_LOGE("WS", "Loi doc WebSocket frame: %d", ret);
        return ret;
    }

    if (ws_pkt.len > 0)
    {
        buf[ws_pkt.len] = '\0';
        if (strcmp((char *)buf, "ping") == 0)
        {
            web_portal_kick(); // Nhận được ping thì gia hạn 5 phút
        }
    }
    return ESP_OK;
}

static esp_err_t ota_update_handler(httpd_req_t *req)
{
    // if (check_auth(req) != ESP_OK)
    //     return ESP_OK;

    esp_ota_handle_t update_handle = 0;
    const esp_partition_t *update_partition = NULL;

    ESP_LOGI(TAG, "Starting OTA Update...");

    update_partition = esp_ota_get_next_update_partition(NULL);
    if (update_partition == NULL)
    {
        ESP_LOGE(TAG, "Passive OTA partition not found");
        return send_json_status(req, false, "partition_not_found");
    }

    ESP_LOGI(TAG, "Writing to partition subtype %d at offset 0x%x",
             update_partition->subtype, (unsigned int)update_partition->address);

    const size_t BUF_SIZE = 8092;
    char *buf = (char *)malloc(BUF_SIZE);
    if (!buf)
    {
        ESP_LOGE(TAG, "Failed to allocate OTA buffer");
        return send_json_status(req, false, "out_of_memory");
    }

    bool image_header_was_checked = false;
    int binary_file_len = 0;
    int remaining = req->content_len;

    while (remaining > 0)
    {
        int ret = httpd_req_recv(req, buf, MIN(remaining, BUF_SIZE));
        if (ret == HTTPD_SOCK_ERR_TIMEOUT)
            continue;
        if (ret <= 0)
        {
            free(buf);
            if (image_header_was_checked)
                esp_ota_end(update_handle);
            return ESP_FAIL;
        }

        int data_offset = 0;

        if (!image_header_was_checked)
        {
            // Quét buffer để tìm byte 0xE9 (Magic byte của ESP32 firmware)
            // Header của FormData thường chứa text, không chứa 0xE9 ở đầu.
            for (int i = 0; i < ret; i++)
            {
                if ((uint8_t)buf[i] == 0xE9)
                {
                    data_offset = i;
                    image_header_was_checked = true;

                    // Bắt đầu OTA Ops
                    esp_err_t err = esp_ota_begin(update_partition, OTA_SIZE_UNKNOWN, &update_handle);
                    if (err != ESP_OK)
                    {
                        ESP_LOGE(TAG, "esp_ota_begin failed (%s)", esp_err_to_name(err));
                        free(buf);
                        return send_json_status(req, false, "ota_begin_failed");
                    }
                    ESP_LOGI(TAG, "Magic byte 0xE9 found at offset %d. OTA Started.", i);
                    break;
                }
            }

            if (!image_header_was_checked)
            {
                remaining -= ret;
                continue;
            }
        }

        if (image_header_was_checked)
        {
            esp_err_t err = esp_ota_write(update_handle, buf + data_offset, ret - data_offset);
            if (err != ESP_OK)
            {
                ESP_LOGE(TAG, "esp_ota_write failed (%s)", esp_err_to_name(err));
                esp_ota_end(update_handle);
                free(buf);
                return send_json_status(req, false, "write_flash_failed");
            }
            binary_file_len += (ret - data_offset);
        }

        remaining -= ret;
    }

    free(buf);

    if (!image_header_was_checked)
    {
        ESP_LOGE(TAG, "No ESP32 firmware (magic byte 0xE9) found in upload");
        return send_json_status(req, false, "invalid_firmware_file");
    }

    esp_err_t ota_end_err = esp_ota_end(update_handle);
    if (ota_end_err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_ota_end failed (%s). Image may be corrupted.", esp_err_to_name(ota_end_err));
        return send_json_status(req, false, "ota_validation_failed");
    }

    esp_err_t err = esp_ota_set_boot_partition(update_partition);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed (%s)", esp_err_to_name(err));
        return send_json_status(req, false, "set_boot_failed");
    }

    ESP_LOGI(TAG, "OTA Success! Prepared to restart.");

    send_json_status(req, true, NULL);

    nvs_handle_t my_handle;
    esp_err_t err_nvs = nvs_open("storage", NVS_READWRITE, &my_handle);
    if (err_nvs == ESP_OK)
    {
        nvs_set_u8(my_handle, "web_mode", 1);
        nvs_commit(my_handle);
        nvs_close(my_handle);
        ESP_LOGI(TAG, "Đã chốt NVS web_mode=1. Web sẽ tự mở lại sau khi Reset.");
    }
    else
    {
        ESP_LOGE(TAG, "Không thể ghi NVS: %s", esp_err_to_name(err_nvs));
    }

    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();

    return ESP_OK;
}

static void system_reboot_task(void *arg)
{
    ESP_LOGW("SYS", "System will reboot in 1 second...");
    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_LOGW("SYS", "Rebooting now!");
    esp_restart();

    vTaskDelete(NULL);
}

esp_err_t reboot_post_handler(httpd_req_t *req)
{
    // if (check_auth(req) != ESP_OK)
    //     return ESP_OK;
    ESP_LOGI("SYS", "Received Reboot request from Web Terminal");
    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READWRITE, &my_handle) == ESP_OK)
    {
        nvs_set_u8(my_handle, "web_mode", 1);
        nvs_commit(my_handle);
        nvs_close(my_handle);
        ESP_LOGI("SYS", "Đã chốt NVS web_mode=1. Web sẽ tự mở lại!");
    }
    else
    {
        ESP_LOGE("SYS", "Lỗi không mở được NVS!");
    }
    const char *resp = "Rebooting...";
    httpd_resp_sendstr(req, resp);

    xTaskCreate(system_reboot_task, "reboot_task", 2048, NULL, 5, NULL);

    return ESP_OK;
}

esp_err_t sysinfo_get_handler(httpd_req_t *req)
{
    // 2. Lấy thông tin chip và bộ nhớ
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    uint32_t free_heap = esp_get_free_heap_size();
    uint32_t min_free_heap = esp_get_minimum_free_heap_size();

    // 3. Tính toán thời gian đã chạy (Uptime)
    uint64_t uptime_sec = esp_timer_get_time() / 1000000;
    uint32_t up_h = uptime_sec / 3600;
    uint32_t up_m = (uptime_sec % 3600) / 60;
    uint32_t up_s = uptime_sec % 60;

    // Lấy thông tin Safe Mode
    int boot_count = app_get_boot_count();
    const char *crash_reason = app_get_last_crash_reason();
    const char *last_step = app_get_last_step();
    bool is_safe_mode = (boot_count >= 4);

    // 4. Đóng gói vào chuỗi Text để gởi về Web
    char buffer[600];
    snprintf(buffer, sizeof(buffer),
             "\n=== ESP32 SYSTEM HEALTH ===\n"
             "System Status : %s\n"
             "Boot Count    : %d / 4\n"
             "Last Reset    : %s\n"
             "Crash At Step : %s\n" // <--- HIỂN THỊ VỊ TRÍ CHẾT Ở ĐÂY
             "---------------------------\n"
             "Chip Model    : ESP32-S3 (%d cores)\n"
             "IDF Version   : %s\n"
             "Free Heap     : %lu Bytes\n"
             "Min Free Heap : %lu Bytes\n"
             "System Uptime : %02lu:%02lu:%02lu\n"
             "===========================\n",
             is_safe_mode ? "⚠️ SAFE MODE (RECOVERY)" : "✅ NORMAL RUNNING",
             boot_count,
             crash_reason,
             last_step, // <--- TRUYỀN BIẾN VÀO ĐÂY
             chip_info.cores,
             esp_get_idf_version(),
             free_heap,
             min_free_heap,
             up_h, up_m, up_s);

    // 5. Gửi về trình duyệt
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_sendstr(req, buffer);

    return ESP_OK;
}

static esp_err_t backup_download_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    char filename[64];
    char disposition_str[128];
    time_t now;
    struct tm timeinfo;

    time(&now);
    localtime_r(&now, &timeinfo);

    if (timeinfo.tm_year > 120)
    {
        snprintf(filename, sizeof(filename), "Attendance_Backup_%02d-%02d-%04d_%02dh%02d.txt",
                 timeinfo.tm_mday, timeinfo.tm_mon + 1, timeinfo.tm_year + 1900,
                 timeinfo.tm_hour, timeinfo.tm_min);
    }
    else
    {
        snprintf(filename, sizeof(filename), "Attendance_Backup_Data.txt");
    }

    snprintf(disposition_str, sizeof(disposition_str), "attachment; filename=\"%s\"", filename);
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_set_hdr(req, "Content-Disposition", disposition_str);

    return app_backup_export_stream(req);
}

static esp_err_t backup_upload_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    int status, prog;
    app_get_restore_status(&status, &prog);
    if (status == 1)
        return send_json_status(req, false, "He thong dang ban Restore");

    FILE *f = fopen("/sdcard/restore.tmp", "w");
    if (!f)
        return send_json_status(req, false, "Loi the SD");

    char buf[1024];
    int remaining = req->content_len;
    while (remaining > 0)
    {
        int ret = httpd_req_recv(req, buf, MIN(remaining, sizeof(buf)));
        if (ret <= 0)
        {
            fclose(f);
            return ESP_FAIL;
        }
        fwrite(buf, 1, ret, f);
        remaining -= ret;
    }
    fclose(f);

    // GỌI XUỐNG APP.C ĐỂ CHẠY TASK
    if (app_trigger_restore() == ESP_OK)
    {
        return send_json_status(req, true, "File uploaded, starting restore...");
    }
    else
    {
        return send_json_status(req, false, "Loi khoi dong Task Restore");
    }
}

static esp_err_t restore_status_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    int status, progress;
    app_get_restore_status(&status, &progress); // Lấy data từ App.c

    char resp[128];
    snprintf(resp, sizeof(resp), "{\"status\":%d, \"progress\":%d}", status, progress);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, resp);
}

static esp_err_t api_volume_get_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
        
    uint8_t vol = 5;
    nvs_handle_t my_handle;
    if (nvs_open("storage", NVS_READONLY, &my_handle) == ESP_OK)
    {
        nvs_get_u8(my_handle, "volume", &vol);
        nvs_close(my_handle);
    }
    
    char res[64];
    snprintf(res, sizeof(res), "{\"volume\": %d}", vol);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, res);
}

static esp_err_t api_volume_post_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    char content[128] = {0};
    int ret = httpd_req_recv(req, content, MIN(req->content_len, sizeof(content) - 1));
    if (ret <= 0) return ESP_FAIL;

    cJSON *json = cJSON_Parse(content);
    if (!json) return ESP_FAIL;

    cJSON *vol_json = cJSON_GetObjectItem(json, "volume");
    if (vol_json && cJSON_IsNumber(vol_json))
    {
        uint8_t vol = (uint8_t)vol_json->valueint;
        if (vol > 10) vol = 10;
        
        nvs_handle_t my_handle;
        if (nvs_open("storage", NVS_READWRITE, &my_handle) == ESP_OK)
        {
            nvs_set_u8(my_handle, "volume", vol);
            nvs_commit(my_handle);
            nvs_close(my_handle);
        }
        
        audio_set_volume(vol);
        
        cJSON_Delete(json);
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"status\":\"success\"}");
    }
    
    cJSON_Delete(json);
    httpd_resp_set_status(req, "400 Bad Request");
    return httpd_resp_sendstr(req, "{\"status\":\"error\"}");
}

esp_err_t start_webserver(void)
{
    if (s_server)
        return ESP_OK;

    ESP_ERROR_CHECK_WITHOUT_ABORT(web_auth_init());

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 40;
    config.max_open_sockets = 7;
    config.stack_size = 8192;
    config.lru_purge_enable = true;

    config.recv_wait_timeout = 20;
    config.send_wait_timeout = 20;

    if (httpd_start(&s_server, &config) != ESP_OK)
    {
        ESP_LOGE(TAG, "Start server failed");
        return ESP_FAIL;
    }

    httpd_uri_t uris[] = {
        {"/", HTTP_GET, root_handler, NULL},
        {"/index.html", HTTP_GET, index_html_handler, NULL},
        {"/api/login", HTTP_POST, api_login_handler, NULL},
        {"/api/logout", HTTP_POST, api_logout_handler, NULL},
        {"/style.css", HTTP_GET, css_handler, NULL},
        {"/favicon.ico", HTTP_GET, favicon_handler, NULL},
        {"/wifi_manager", HTTP_GET, wifi_manager_handler, NULL},
        {"/settings", HTTP_GET, settings_handler, NULL},
        {"/wifi_manager/getSsid", HTTP_GET, get_ssid_handler, NULL},
        {"/wifi_manager/scan", HTTP_GET, scan_trigger_handler, NULL},
        {"/wifi_manager/scan_results", HTTP_GET, scan_results_handler, NULL},
        {"/list", HTTP_GET, members_list_handler, NULL},
        {"/wifi_manager/cfgwifi", HTTP_POST, cfgwifi_handler, NULL},
        {"/add", HTTP_POST, members_add_handler, NULL},
        {"/delete", HTTP_POST, members_delete_handler, NULL},
        {"/delete_all", HTTP_POST, members_delete_all_handler, NULL},
        {"/edit", HTTP_POST, members_edit_handler, NULL},
        {"/enroll", HTTP_POST, members_enroll_handler, NULL},
        {"/settings/change_password", HTTP_POST, settings_change_password_handler, NULL},
        // {"/settings/master_status", HTTP_GET, master_status_handler, NULL},
        // {"/settings/enroll_master", HTTP_POST, enroll_master_handler, NULL},

        {"/debug/update", HTTP_POST, ota_update_handler, NULL},
        {"/enroll_status", HTTP_GET, enroll_status_handler, NULL},
        {"/ping", HTTP_GET, ping_handler, NULL},
        {"/debug", HTTP_GET, debug_get_handler, NULL, true},
        {"/ws", HTTP_GET, ws_handler, NULL, true},
        {"/debug/reboot", HTTP_POST, reboot_post_handler, NULL},
        {"/debug/sysinfo", HTTP_GET, sysinfo_get_handler, NULL},
        {"/common.js", HTTP_GET, common_js_get_handler, NULL},
        {"/logs_data", HTTP_GET, members_logs_list_handler, NULL},
        {"/logs_delete", HTTP_POST, members_logs_delete_handler, NULL},
        {"/logs_view", HTTP_GET, members_logs_view_handler, NULL},
        {"/download_logs", HTTP_GET, members_logs_download_handler, NULL},
        {"/api/backup", HTTP_GET, backup_download_handler, NULL},
        {"/api/restore", HTTP_POST, backup_upload_handler, NULL},
        {"/api/restore_status", HTTP_GET, restore_status_handler, NULL},
        {"/api/volume", HTTP_GET, api_volume_get_handler, NULL},
        {"/api/volume", HTTP_POST, api_volume_post_handler, NULL}
    };

    int num_uris = sizeof(uris) / sizeof(uris[0]);
    for (int i = 0; i < num_uris; i++)
    {
        esp_err_t err = httpd_register_uri_handler(s_server, &uris[i]);
        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "Register URI failed: %s (%s)", uris[i].uri, esp_err_to_name(err));
            httpd_stop(s_server);
            s_server = NULL;
            return err;
        }
    }

    ESP_LOGI(TAG, "HTTP Server started with %d URIs", num_uris);

    return ESP_OK;
}

void stop_webserver(void)
{
    if (s_server)
    {
        httpd_stop(s_server);
        s_server = NULL;
    }
}

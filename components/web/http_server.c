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

#include "app.h"
#include "wifi_manager.h"
#include "web_auth.h"
#include "sync_service.h"
#include "web_portal.h"
#include "http_client_.h"
#include "app_mdns.h"
#include "nvs.h"
#include "Sheet.h"
#define IP_LOCK_TIMEOUT_SEC 300
#define MAX_JSON_BODY_SIZE 4096

static const char *TAG = "HTTP_SERVER";
static httpd_handle_t s_server = NULL;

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
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)members_html_start, members_html_end - members_html_start);
}

// GET /style.css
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

static esp_err_t scan_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json");
    const size_t BUF_SIZE = 4096;
    char *buf = malloc(BUF_SIZE);

    if (!buf)
    {
        ESP_LOGE(TAG, "Failed to allocate memory for scan buffer");
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No mem");
    }

    esp_err_t err = wifi_manager_scan(buf, BUF_SIZE);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "wifi_manager_scan failed: %s", esp_err_to_name(err));
        free(buf);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Scan failed");
    }

    esp_err_t ret = httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);

    free(buf);
    return ret;
}

static esp_err_t cfgwifi_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    size_t total = req->content_len;
    if (total > 1024)
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Body too large");

    char *body = malloc(total + 1);
    if (!body)
        return ESP_ERR_NO_MEM;

    int rec = 0;
    while (rec < total)
    {
        int r = httpd_req_recv(req, body + rec, total - rec);
        if (r == HTTPD_SOCK_ERR_TIMEOUT)
        {
            continue;
        }
        if (r <= 0)
        {
            free(body);
            return ESP_FAIL;
        }
        rec += r;
    }
    body[total] = 0;

    char ssid[64] = {0}, pass[64] = {0};
    bool ok = form_get_value(body, "ssid", ssid, sizeof(ssid));
    form_get_value(body, "pass", pass, sizeof(pass));
    free(body);

    if (!ok || ssid[0] == '\0')
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing SSID");
    }
    esp_err_t err = wifi_manager_connect_new(ssid, pass);

    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/wifi_manager");
    return httpd_resp_sendstr(req, (err == ESP_OK) ? "Redirecting..." : "Connect failed");
}

static esp_err_t members_enroll_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    app_user_t user_info = {0};
    cJSON *item;

    // --- 1. Parsing thông tin User (Giữ nguyên) ---
    if ((item = cJSON_GetObjectItem(root, "name")))
        strncpy(user_info.name, item->valuestring, sizeof(user_info.name) - 1);

    if ((item = cJSON_GetObjectItem(root, "student_id")))
        strncpy(user_info.student_id, item->valuestring, sizeof(user_info.student_id) - 1);

    if ((item = cJSON_GetObjectItem(root, "class")))
        strncpy(user_info.class, item->valuestring, sizeof(user_info.class) - 1);

    if ((item = cJSON_GetObjectItem(root, "dob")) && item->valuestring)
        strncpy(user_info.dob, item->valuestring, sizeof(user_info.dob) - 1);

    if ((item = cJSON_GetObjectItem(root, "gender")) && item->valuestring)
        strncpy(user_info.gender, item->valuestring, sizeof(user_info.gender) - 1);

    // --- 2. Parsing loại đăng ký (MỚI THÊM) ---
    int enroll_type = 0; // Mặc định là 0 (Finger)
    if ((item = cJSON_GetObjectItem(root, "type")) && item->valuestring)
    {
        if (strcmp(item->valuestring, "card") == 0)
        {
            enroll_type = 1; // 1 = Card
        }
    }

    cJSON_Delete(root);

    if (user_info.student_id[0] == '\0')
    {
        return send_json_status(req, false, "missing_student_id");
    }

    app_res_t result = {0};

    esp_err_t err = app_user_enroll(&user_info, enroll_type, &result);

    if (err == ESP_OK)
    {
        if (enroll_type == 0)
        {
            ESP_LOGI(TAG, "Enroll Finger Success. ID: %d", result.finger_id);
        }
        else
        {
            ESP_LOGI(TAG, "Enroll Card Success. UID: %s", result.card_uid);
        }
        return send_json_status(req, true, NULL);
    }
    else
    {
        ESP_LOGE(TAG, "Enroll HTTP failed: %s", esp_err_to_name(err));
        return send_json_status(req, false, "enroll_failed");
    }
}

static esp_err_t members_list_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
    {
        return ESP_OK;
    }

    set_no_cache(req);
    httpd_resp_set_type(req, "application/json; charset=utf-8");

    if (Sheet_List_Begin() != ESP_OK)
    {
        return httpd_resp_sendstr(req, "[]");
    }

    // 4. Bắt đầu gửi JSON Array: Gửi dấu mở ngoặc "["
    // Sử dụng httpd_resp_send_chunk để gửi từng phần
    if (httpd_resp_send_chunk(req, "[", 1) != ESP_OK)
    {
        Sheet_List_End();
        return ESP_FAIL;
    }

    Student_Sheet_Object_t stu;
    // Cấp phát buffer tạm để chứa chuỗi JSON của 1 sinh viên.
    // 512 bytes là đủ cho một object JSON sinh viên.
    char *json_buffer = malloc(512);
    if (!json_buffer)
    {
        ESP_LOGE(TAG, "Failed to allocate memory for JSON buffer");
        Sheet_List_End();
        // Gửi chunk cuối cùng để kết thúc response dù có lỗi
        httpd_resp_send_chunk(req, NULL, 0);
        return ESP_ERR_NO_MEM;
    }

    bool first_item = true;

    // 5. Vòng lặp đọc từng sinh viên từ file
    while (Sheet_List_Next(&stu) == ESP_OK)
    {
        // Nếu không phải phần tử đầu tiên, gửi dấu phẩy "," trước để ngăn cách các object JSON
        if (!first_item)
        {
            if (httpd_resp_send_chunk(req, ",", 1) != ESP_OK)
            {
                free(json_buffer);
                Sheet_List_End();
                return ESP_FAIL;
            }
        }
        first_item = false;

        // 6. Format dữ liệu sinh viên thành chuỗi JSON
        // Lưu ý: Đảm bảo các trường trong struct Student_Sheet_Object_t khớp với format
        // Giả sử struct Student_Sheet_Object_t có các trường: student_id, name, clazz, birthday, ismale, finger_uid, card_uid
        int len = snprintf(json_buffer, 512,
                           "{"
                           "\"id\":\"%.*s\","
                           "\"name\":\"%.*s\","
                           "\"class\":\"%.*s\","
                           "\"dob\":\"%lld\","  // Giả sử birthday là int64 timestamp
                           "\"gender\":\"%s\"," // ismale là bool/int -> chuyển thành chuỗi "Male"/"Female"
                           "\"finger_id\":%u,"
                           "\"rfid\":\"%.*s\""
                           "}",
                           (int)sizeof(stu.student_id), stu.student_id,
                           (int)sizeof(stu.name), stu.name,
                           (int)sizeof(stu.clazz), stu.clazz,
                           stu.birthday,
                           stu.ismale ? "Male" : "Female",
                           stu.finger_uid,
                           (int)sizeof(stu.card_uid), stu.card_uid);

        // 7. Gửi chuỗi JSON của user này đi ngay lập tức
        if (len > 0)
        {
            if (httpd_resp_send_chunk(req, json_buffer, len) != ESP_OK)
            {
                free(json_buffer);
                Sheet_List_End();
                return ESP_FAIL;
            }
        }
    }

    // 8. Kết thúc JSON Array: Gửi dấu đóng ngoặc "]"
    httpd_resp_send_chunk(req, "]", 1);

    httpd_resp_send_chunk(req, NULL, 0);

    free(json_buffer);
    Sheet_List_End();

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

    char student_id[32] = {0};
    int finger_id = -1;

    cJSON *item = cJSON_GetObjectItem(root, "student_id");
    if (cJSON_IsString(item))
        strncpy(student_id, item->valuestring, sizeof(student_id) - 1);

    item = cJSON_GetObjectItem(root, "finger_id");
    if (cJSON_IsNumber(item))
        finger_id = item->valueint;
    else if (cJSON_IsString(item))
        finger_id = atoi(item->valuestring);

    if (student_id[0] == 0 && finger_id < 0)
        return send_json_status(req, false, "missing_args");
    esp_err_t err = app_user_delete(student_id, finger_id);
    return send_json_status(req, err == ESP_OK, err == ESP_OK ? NULL : "delete_failed");
}

static esp_err_t members_update_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
    set_no_cache(req);

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    app_user_t user_info = {0};
    cJSON *item;
    if ((item = cJSON_GetObjectItem(root, "student_id")))
        strncpy(user_info.student_id, item->valuestring, sizeof(user_info.student_id) - 1);
    if ((item = cJSON_GetObjectItem(root, "name")))
        strncpy(user_info.name, item->valuestring, sizeof(user_info.name) - 1);
    if ((item = cJSON_GetObjectItem(root, "class")))
        strncpy(user_info.class, item->valuestring, sizeof(user_info.class) - 1);
    cJSON_Delete(root);

    if (user_info.student_id[0] == 0)
        return send_json_status(req, false, "missing_student_id");

    esp_err_t err = app_user_update(&user_info);

    return send_json_status(req, err == ESP_OK, err == ESP_OK ? NULL : "update_failed");
}

static esp_err_t members_sync_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);
    http_drain_body(req);

    esp_err_t err = sync_service_trigger_from_web();

    if (err == ESP_ERR_INVALID_STATE)
    {
        return send_json_status(req, false, "busy");
    }
    else if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Sync trigger failed: %s", esp_err_to_name(err));
        return send_json_status(req, false, "trigger_failed");
    }

    return send_json_status(req, true, NULL);
}

static esp_err_t settings_get_google_config_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;
    set_no_cache(req);

    // Lấy thông tin từ http_client (đã bao gồm URL, Mode, Email, Configured status)
    google_config_t config = {0};
    http_client_get_google_config(&config);

    char *json_resp = malloc(1024);
    if (!json_resp)
        return ESP_FAIL;

    // Trả về JSON cho Frontend hiển thị
    snprintf(json_resp, 1024,
             "{\"mode\":\"%s\", \"gas_url\":\"%s\", \"user_email\":\"%s\", \"configured\":%s}",
             (config.mode == GAS_MODE_AUTO) ? "auto" : "manual",
             config.url,
             config.email,
             config.is_configured ? "true" : "false");

    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_sendstr(req, json_resp);

    free(json_resp);
    return ret;
}

static esp_err_t settings_save_google_config_handler(httpd_req_t *req)
{
    // 1. Check quyền
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;
    set_no_cache(req);

    // 2. Parse JSON
    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    cJSON *mode_item = cJSON_GetObjectItem(root, "mode");
    const char *mode = (cJSON_IsString(mode_item)) ? mode_item->valuestring : "manual";

    esp_err_t err = ESP_FAIL;
    char msg[64] = {0};
    char generated_url[512] = {0};

    // --- CASE 1: MANUAL (User bấm Save ở tab Manual -> LƯU VÀO NVS) ---
    if (strcmp(mode, "manual") == 0)
    {
        cJSON *url_item = cJSON_GetObjectItem(root, "gas_url");
        if (cJSON_IsString(url_item) && url_item->valuestring[0] != '\0')
        {
            // Gọi hàm lưu chính thức
            err = http_client_set_manual(url_item->valuestring);
            if (err != ESP_OK)
                strcpy(msg, "save_error");
        }
        else
        {
            strcpy(msg, "missing_url");
            err = ESP_ERR_INVALID_ARG;
        }
    }
    // --- CASE 2: AUTO (User bấm Save ở tab Auto -> CHỈ XIN LINK, KHÔNG LƯU) ---
    else if (strcmp(mode, "auto") == 0)
    {
        cJSON *email_item = cJSON_GetObjectItem(root, "user_email");
        if (cJSON_IsString(email_item) && email_item->valuestring[0] != '\0')
        {
            // Gọi hàm xin link (chưa lưu NVS)
            err = http_client_generate_url_from_email(email_item->valuestring, generated_url, sizeof(generated_url));

            if (err != ESP_OK)
            {
                strcpy(msg, "master_server_error"); // Lỗi kết nối đến Google Script
            }
        }
        else
        {
            strcpy(msg, "missing_email");
            err = ESP_ERR_INVALID_ARG;
        }
    }
    else
    {
        strcpy(msg, "invalid_mode");
    }

    cJSON_Delete(root);

    // 3. Trả về JSON Response
    httpd_resp_set_type(req, "application/json");
    char resp_str[1024];

    if (err == ESP_OK)
    {
        if (strcmp(mode, "auto") == 0 && strlen(generated_url) > 0)
        {
            snprintf(resp_str, sizeof(resp_str), "{\"status\":\"generated\", \"sheet_link\":\"%s\"}", generated_url);
        }
        else
        {
            snprintf(resp_str, sizeof(resp_str), "{\"status\":\"saved\"}");
        }
    }
    else
    {
        snprintf(resp_str, sizeof(resp_str), "{\"status\":\"fail\", \"message\":\"%s\"}", msg);
    }

    return httpd_resp_sendstr(req, resp_str);
}

static esp_err_t members_save_url_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

    set_no_cache(req);

    cJSON *root = NULL;
    if (http_get_json_body(req, &root) != ESP_OK)
        return ESP_FAIL;

    cJSON *item = cJSON_GetObjectItem(root, "gas_url");
    esp_err_t err = ESP_FAIL;
    const char *err_msg = "update_failed";

    if (cJSON_IsString(item) && item->valuestring != NULL && item->valuestring[0] != '\0')
    {
        err = _http_client_update_url(item->valuestring);
    }
    else
    {
        err = ESP_ERR_INVALID_ARG;
        err_msg = "missing_gas_url";
    }

    cJSON_Delete(root);
    if (err == ESP_OK)
    {
        return send_json_status(req, true, NULL);
    }
    else
    {
        return send_json_status(req, false, err_msg);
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

        // Map mã lỗi trả về thành thông báo JSON dễ hiểu cho Frontend
        switch (err)
        {
        case ESP_OK:
            msg = NULL; // Success
            break;
        case ESP_ERR_INVALID_ARG:
            msg = "wrong_old_pass"; // Mật khẩu cũ không khớp
            break;
        case ESP_ERR_INVALID_SIZE:
            msg = "invalid_len"; // Mật khẩu mới quá dài (>32) hoặc rỗng
            break;
        default:
            msg = "nvs_error"; // Lỗi lưu trữ hệ thống
            break;
        }
    }
    else
    {
        msg = "missing_fields";
    }

    cJSON_Delete(root); // Dọn dẹp

    return send_json_status(req, err == ESP_OK, msg);
}

static void deep_sleep_timer_cb(void *arg)
{
    ESP_LOGW(TAG, "Entering Deep Sleep now...");
    sync_service_enter_deep_sleep();
}

static esp_err_t deep_sleep_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
        return ESP_OK;
    http_drain_body(req);

    send_json_status(req, true, "sleeping_in_500ms");

    esp_timer_create_args_t args = {
        .callback = deep_sleep_timer_cb,
        .name = "ds_timer"};
    esp_timer_handle_t timer;
    esp_timer_create(&args, &timer);
    esp_timer_start_once(timer, 500000); // 500ms

    return ESP_OK;
}

static esp_err_t members_get_url_handler(httpd_req_t *req)
{
    if (check_permissions(req, false) != ESP_OK)
    {
        return ESP_OK;
    }

    set_no_cache(req);

    char url_buf[512] = {0};
    http_client_get_url(url_buf, sizeof(url_buf));

    char resp[600] = {0};
    snprintf(resp, sizeof(resp), "{\"url\":\"%s\"}", url_buf);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, resp);
}

static esp_err_t ota_update_handler(httpd_req_t *req)
{
    if (check_permissions(req, true) != ESP_OK)
        return ESP_OK;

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

    const size_t BUF_SIZE = 1024;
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
            for (int i = 0; i < ret; i++)
            {
                if ((uint8_t)buf[i] == 0xE9)
                {
                    data_offset = i;
                    image_header_was_checked = true;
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

    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();

    return ESP_OK;
}

esp_err_t start_webserver(void)
{
    if (s_server)
        return ESP_OK;

    ESP_ERROR_CHECK_WITHOUT_ABORT(web_auth_init());

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 20;
    config.stack_size = 8192;
    config.lru_purge_enable = true;

    if (httpd_start(&s_server, &config) != ESP_OK)
    {
        ESP_LOGE(TAG, "Start server failed");
        return ESP_FAIL;
    }

    httpd_uri_t uris[] = {
        {"/", HTTP_GET, root_handler, NULL},
        {"/style.css", HTTP_GET, css_handler, NULL},
        {"/favicon.ico", HTTP_GET, favicon_handler, NULL},
        {"/wifi_manager", HTTP_GET, wifi_manager_handler, NULL},
        {"/settings", HTTP_GET, settings_handler, NULL},
        {"/wifi_manager/getSsid", HTTP_GET, get_ssid_handler, NULL},
        {"/wifi_manager/scan", HTTP_GET, scan_handler, NULL},
        {"/list", HTTP_GET, members_list_handler, NULL},
        {"/wifi_manager/cfgwifi", HTTP_POST, cfgwifi_handler, NULL},
        {"/enroll", HTTP_POST, members_enroll_handler, NULL},
        {"/delete", HTTP_POST, members_delete_handler, NULL},
        {"/update", HTTP_POST, members_update_handler, NULL},
        {"/sync", HTTP_POST, members_sync_handler, NULL},
        {"/get-url", HTTP_GET, members_get_url_handler, NULL},
        {"/url", HTTP_POST, members_save_url_handler, NULL},
        {"/settings/change_password", HTTP_POST, settings_change_password_handler, NULL},
        {"/settings/deep_sleep", HTTP_POST, deep_sleep_handler, NULL},
        {"/settings/get_google_config", HTTP_GET, settings_get_google_config_handler, NULL},
        {"/settings/google_config", HTTP_POST, settings_save_google_config_handler, NULL},
        {"/settings/update", HTTP_POST, ota_update_handler, NULL}};

    int num_uris = sizeof(uris) / sizeof(uris[0]);
    for (int i = 0; i < num_uris; i++)
    {
        httpd_register_uri_handler(s_server, &uris[i]);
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
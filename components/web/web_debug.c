
#include "web_debug.h"
#include <string.h>
#include <stdarg.h>
#include "esp_log.h"
#include "string.h"
#include "esp_http_server.h"

extern httpd_handle_t s_server;

static bool is_logging = false;

static void send_to_all_ws_client(httpd_handle_t server, httpd_ws_frame_t *frame)
{
    size_t max_clients = 7;
    int fds[7];
    size_t client_count = max_clients;

    if (httpd_get_client_list(server, &client_count, fds) == ESP_OK)
    {
        for (size_t i = 0; i < client_count; i++)
        {
            if (httpd_ws_get_fd_info(server, fds[i]) == HTTPD_WS_CLIENT_WEBSOCKET)
            {
                httpd_ws_send_frame_async(server, fds[i], frame);
            }
        }
    }
}

int web_vprintf(const char *fmt, va_list args)
{
    // 1. Luôn in ra cổng USB để xem qua cáp
    int len = vprintf(fmt, args);

    if (s_server == NULL || is_logging)
    {
        return len;
    }

    is_logging = true; // Khóa lại

    char buffer[256];
    int vlen = vsnprintf(buffer, sizeof(buffer), fmt, args);

    if (vlen > 0)
    {
        if (strstr(buffer, "httpd") == NULL && strstr(buffer, "HTTP_Client") == NULL)
        {
            httpd_ws_frame_t ws_pkt;
            memset(&ws_pkt, 0, sizeof(httpd_ws_frame_t));
            ws_pkt.payload = (uint8_t *)buffer;
            ws_pkt.len = vlen;
            ws_pkt.type = HTTPD_WS_TYPE_TEXT;

            send_to_all_ws_client(s_server, &ws_pkt);
        }
    }

    is_logging = false; // Mở khóa
    return len;
}
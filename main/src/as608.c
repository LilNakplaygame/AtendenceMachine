#include "as608.h"

#include <string.h>
#include <inttypes.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/event_groups.h"

#include "esp_err.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_mac.h"

#include "driver/uart.h"
#include "sdkconfig.h"

#define AS608_START_CODE 0xEF01
#define AS608_MAX_PACKET_LEN 64
#define AS608_PACKET_CMD 0x01
#define AS608_PACKET_ACK 0x07

#define PS_GETIMAGE 0x01
#define PS_GENCHAR 0x02
#define PS_MATCH 0x03
#define PS_SEARCH 0x04
#define PS_REGMODEL 0x05
#define PS_STORECHAR 0x06
#define PS_LOADCHAR 0x07
#define PS_UPCHAR 0x08
#define PS_DOWNCHAR 0x09
#define PS_UPIMAGE 0x0A
#define PS_DOWNIMAGE 0x0B
#define PS_DELETECHAR 0x0C
#define PS_EMPTY 0x0D
#define PS_WRITEREG 0x0E
#define PS_READSYSPARA 0x0F
#define PS_ENROLL 0x10
#define PS_IDENTIFY 0x11
#define PS_SETPWD 0x12
#define PS_VFYPWD 0x13
#define PS_GETRANDOMCODE 0x14
#define PS_SETCHIPADDR 0x15
#define PS_READINFPAGE 0x16
#define PS_PORT_CONTROL 0x17
#define PS_WRITENOTEPAD 0x18
#define PS_READNOTEPAD 0x19
#define PS_BURNCODE 0x1A
#define PS_HIGHSPEEDSEARCH 0x1B
#define PS_GENBINIMAGE 0x1C
#define PS_VALIDTEMPLETENUM 0x1D
#define PS_USERGPIOCOMMAND 0x1E
#define PS_READINDEXTABLE 0x1F

#define AS608_TIMEOUT_FAST 1000
#define AS608_TIMEOUT_MEDIUM 2000
#define AS608_TIMEOUT_SLOW 3000
#define AS608_TIMEOUT_VERY_SLOW 7000

#define CHECK(call_)             \
    do                           \
    {                            \
        esp_err_t __r = (call_); \
        if (__r != ESP_OK)       \
        {                        \
            return __r;          \
        }                        \
    } while (0)

typedef struct
{
    uint16_t status_req;
    uint16_t sys_iden_code;
    uint16_t finger_lib_size;
    uint16_t sec_level;
    uint32_t dev_address;
    uint16_t data_pac_size;
    uint16_t bau_set;
} as608_sys_para;

static inline void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v);
}

static inline void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v);
}

static uart_port_t as608_uart = AS608_UART_NUM;
static QueueHandle_t uart_queue;

static as608_sys_para sys_param;

static const char *TAG = "AS608";

// UART functions for AS608
static void as608_uart_init(void)
{
    uart_config_t uart_config = {
        .baud_rate = AS608_UART_BAUDRATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_APB};
    ESP_ERROR_CHECK(uart_param_config(AS608_UART_NUM, &uart_config));
    ESP_ERROR_CHECK(uart_set_pin(AS608_UART_NUM, AS608_UART_TX_PIN, AS608_UART_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(AS608_UART_NUM, AS608_UART_BUF_SIZE * 2, AS608_UART_BUF_SIZE * 2, 10, &uart_queue, 0));
}

static void log_as608_error(uint8_t code)
{
    switch (code)
    {
    case 0x00:
        ESP_LOGW(TAG, "Command executed successfully");
        break;
    case 0x01:
        ESP_LOGE(TAG, "Error receiving data packet");
        break;
    case 0x02:
        ESP_LOGE(TAG, "No finger detected");
        break;
    case 0x03:
        ESP_LOGE(TAG, "Failed to enroll image into RAM");
        break;
    case 0x04:
        ESP_LOGE(TAG, "Image too small, no features extracted");
        break;
    case 0x05:
        ESP_LOGE(TAG, "Image too large/small, no features extracted");
        break;
    case 0x06:
        ESP_LOGE(TAG, "Image too noisy (high noise)");
        break;
    case 0x07:
        ESP_LOGE(TAG, "Image too noisy (low quality)");
        break;
    case 0x08:
        ESP_LOGE(TAG, "Fingerprints do not match");
        break;
    case 0x09:
        ESP_LOGE(TAG, "Template not found");
        break;
    case 0x0A:
        ESP_LOGE(TAG, "Failed to merge templates");
        break;
    case 0x0B:
        ESP_LOGE(TAG, "PageID address out of range");
        break;
    case 0x0C:
        ESP_LOGE(TAG, "Failed to read template from memory");
        break;
    case 0x0D:
        ESP_LOGE(TAG, "Failed to read template from flash");
        break;
    case 0x0E:
        ESP_LOGE(TAG, "Upload feature failed");
        break;
    case 0x0F:
        ESP_LOGE(TAG, "Upload image failed");
        break;
    case 0x10:
        ESP_LOGE(TAG, "Delete template failed");
        break;
    case 0x11:
        ESP_LOGE(TAG, "Failed to clear library");
        break;
    case 0x12:
        ESP_LOGE(TAG, "Sensor not responding");
        break;
    case 0x13:
        ESP_LOGE(TAG, "No valid image");
        break;
    case 0x14:
        ESP_LOGE(TAG, "Memory system error");
        break;
    case 0x15:
        ESP_LOGE(TAG, "Invalid area/poor image quality");
        break;
    case 0x16:
        ESP_LOGE(TAG, "Password verification error");
        break;
    case 0x17:
        ESP_LOGE(TAG, "Unable to write due to relocation error");
        break;
    case 0x18:
        ESP_LOGE(TAG, "Flash write error");
        break;
    case 0x19:
        ESP_LOGE(TAG, "Flash read error");
        break;
    case 0x1A:
        ESP_LOGE(TAG, "Invalid command");
        break;
    case 0x1B:
        ESP_LOGE(TAG, "Unsupported command");
        break;
    case 0x1C:
        ESP_LOGE(TAG, "Invalid parameter");
        break;
    case 0x1D:
        ESP_LOGE(TAG, "Flash write failure");
        break;
    case 0x1E:
        ESP_LOGE(TAG, "Flash read failure");
        break;
    case 0x1F:
        ESP_LOGE(TAG, "Incorrect flash size");
        break;
    case 0xF0:
        ESP_LOGE(TAG, "Flash write timeout");
        break;
    case 0xF1:
        ESP_LOGE(TAG, "Flash write incorrect size");
        break;
    case 0xF2:
        ESP_LOGE(TAG, "Flash erase error during write");
        break;
    case 0xF3:
        ESP_LOGE(TAG, "Data lost during flash write");
        break;
    case 0xF4:
        ESP_LOGE(TAG, "Flash read invalid data");
        break;
    case 0xF5:
        ESP_LOGE(TAG, "Flash read invalid address");
        break;
    case 0xF6:
        ESP_LOGE(TAG, "Flash read invalid information");
        break;
    case 0xF7:
        ESP_LOGE(TAG, "Flash read nonexistent data");
        break;
    case 0xF8:
        ESP_LOGE(TAG, "Enrollment failed");
        break;
    case 0xF9:
        ESP_LOGE(TAG, "Unknown error");
        break;
    default:
        ESP_LOGE(TAG, "Unrecognized error code: 0x%02X", code);
        break;
    }
}

static uint16_t as608_checksum(const uint8_t *packet, int start, int end)
{
    uint16_t sum = 0;
    for (int i = start; i < end; i++)
    {
        sum += packet[i];
    }
    return sum;
}

static esp_err_t as608_send_packet(uint8_t cmd, const uint8_t *data, uint16_t data_len)
{
    uint8_t packet[AS608_MAX_PACKET_LEN];
    int index = 0;
    packet[index++] = (AS608_START_CODE >> 8) & 0xFF;
    packet[index++] = (AS608_START_CODE) & 0xFF;
    packet[index++] = (AS608_ADDR >> 24) & 0xFF;
    packet[index++] = (AS608_ADDR >> 16) & 0xFF;
    packet[index++] = (AS608_ADDR >> 8) & 0xFF;
    packet[index++] = (AS608_ADDR) & 0xFF;
    packet[index++] = AS608_PACKET_CMD;
    uint16_t packet_len = (uint16_t)(data_len + 3);
    put_u16(&packet[index], packet_len);
    index += 2;
    packet[index++] = cmd;
    if (data_len > 0 && data)
    {
        memcpy(&packet[index], data, data_len);
        index += data_len;
    }
    uint16_t checksum = as608_checksum(packet, 6, index);
    put_u16(&packet[index], checksum);
    index += 2;
    ESP_LOG_BUFFER_HEXDUMP(TAG, packet, index, ESP_LOG_INFO);
    return (uart_write_bytes(as608_uart, (const char *)packet, index) == -1) ? ESP_FAIL : ESP_OK;
}

static esp_err_t as608_receive_ack(uint8_t *buffer, size_t buf_len, uint32_t timeout_ms)
{
    int total_len = 0;
    uint32_t start = (uint32_t)(esp_timer_get_time() / 1000);
    uart_event_t event;

    while (((uint32_t)(esp_timer_get_time() / 1000) - start) < timeout_ms)
    {
        // Chờ sự kiện UART với timeout ngắn
        if (xQueueReceive(uart_queue, &event, pdMS_TO_TICKS(50)) == pdTRUE)
        {
            if (event.type == UART_DATA)
            {
                // Đọc dữ liệu có sẵn
                int len = uart_read_bytes(as608_uart, buffer + total_len, buf_len - total_len, 0);
                if (len > 0)
                {
                    total_len += len;
                }
                // Kiểm tra nếu có đủ dữ liệu cho gói tin
                if (total_len >= 12)
                {
                    if (buffer[0] != 0xEF || buffer[1] != 0x01)
                    {
                        ESP_LOGE(TAG, "Wrong header: 0x%02X 0x%02X", buffer[0], buffer[1]);
                        return ESP_FAIL;
                    }
                    uint8_t type = buffer[6];
                    uint8_t ret = buffer[9];
                    log_as608_error(ret);
                    if (type != AS608_PACKET_ACK || ret != 0x00)
                    {
                        return ESP_FAIL;
                    }
                    uint16_t packet_len = (uint16_t)((buffer[7] << 8) | buffer[8]);
                    int need_len = packet_len + 9;
                    if (total_len < need_len)
                    {
                        continue; // Chờ thêm dữ liệu
                    }
                    uint16_t calc = as608_checksum(buffer, 6, 9 + packet_len - 2);
                    uint16_t recv = (uint16_t)((buffer[9 + packet_len - 2] << 8) | buffer[9 + packet_len - 1]);
                    if (calc != recv)
                    {
                        ESP_LOGE(TAG, "Error checksum: calc = 0x%04" PRIX16 ", recv: 0x%04" PRIX16, calc, recv);
                        return ESP_FAIL;
                    }
                    ESP_LOGI(TAG, "Nhan goi thanh cong, len = %d", total_len);
                    return ESP_OK;
                }
            }
            else if (event.type == UART_BUFFER_FULL || event.type == UART_FIFO_OVF)
            {
                ESP_LOGE(TAG, "UART buffer overflow");
                uart_flush_input(as608_uart);
                return ESP_FAIL;
            }
        }
    }
    ESP_LOG_BUFFER_HEXDUMP(TAG, buffer, total_len, ESP_LOG_INFO);
    return ESP_ERR_TIMEOUT;
}

static esp_err_t as608_setaddress(uint32_t address)
{
    uint8_t data[4];
    put_u32(data, address);
    CHECK(as608_send_packet(PS_SETCHIPADDR, data, sizeof(data)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
}

static esp_err_t as608_setsyspara(uint8_t num, uint8_t contents)
{
    uint8_t data[2] = {num, contents};
    CHECK(as608_send_packet(PS_WRITEREG, data, sizeof(data)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
}

static esp_err_t as608_readsyspara(void)
{
    CHECK(as608_send_packet(PS_READSYSPARA, NULL, 0));
    uint8_t ack[28];
    CHECK(as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST));
    sys_param.status_req = (uint16_t)((ack[10] << 8) | ack[11]);
    sys_param.sys_iden_code = (uint16_t)((ack[12] << 8) | ack[13]);
    sys_param.finger_lib_size = (uint16_t)((ack[14] << 8) | ack[15]);
    sys_param.sec_level = (uint16_t)((ack[16] << 8) | ack[17]);
    sys_param.dev_address = (uint32_t)((ack[18] << 24) | (ack[19] << 16) | (ack[20] << 8) | ack[21]);
    sys_param.data_pac_size = (uint16_t)((ack[22] << 8) | ack[23]);
    sys_param.bau_set = (uint16_t)((ack[24] << 8) | ack[25]);
    return ESP_OK;
}

static esp_err_t as608_auto_baudset(int baud_target)
{
    uint8_t as608_bau = (uint8_t)(baud_target / 9600);
    int trial;
    esp_err_t ret;
    for (int i = 0; i < 12; i++)
    {
        trial = (i + 1) * 9600;
        uart_set_baudrate(as608_uart, trial);
        ret = as608_setsyspara(0x04, as608_bau);
        if (ret == ESP_OK)
        {
            ESP_LOGI(TAG, "Successfully set new baudrate: %d", trial);
            uart_set_baudrate(as608_uart, baud_target);
            return ESP_OK;
        }
        ESP_LOGI(TAG, "Trial baudrate %d failed, continuing...", trial);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    ESP_LOGE(TAG, "Unable to find suitable baudrate after 12 attempts");
    return ESP_FAIL;
}

static esp_err_t as608_vfypwd(uint32_t pass)
{
    uint8_t data[4];
    put_u32(data, pass);
    CHECK(as608_send_packet(PS_VFYPWD, data, sizeof(data)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
}

static esp_err_t as608_setpwd(uint32_t pass)
{
    uint8_t data[4];
    put_u32(data, pass);
    CHECK(as608_send_packet(PS_SETPWD, data, sizeof(data)));
    uint8_t ack[11];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
}

static esp_err_t as608_control(uint8_t code)
{
    CHECK(as608_send_packet(PS_PORT_CONTROL, &code, sizeof(code)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
}

static esp_err_t as608_templeteNum(uint16_t *n)
{
    CHECK(as608_send_packet(PS_VALIDTEMPLETENUM, NULL, 0));
    uint8_t ack[14];
    CHECK(as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST));
    *n = (uint16_t)((ack[10] << 8) | ack[11]);
    return ESP_OK;
}

static esp_err_t as608_gr_identify(uint16_t *page_id, uint16_t *match_score)
{
    CHECK(as608_send_packet(PS_IDENTIFY, NULL, 0));
    uint8_t ack[16];
    CHECK(as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW));
    *page_id = (uint16_t)((ack[10] << 8) | ack[11]);
    *match_score = (uint16_t)((ack[12] << 8) | ack[13]);
    return ESP_OK;
}

static esp_err_t as608_upimage(void)
{
    CHECK(as608_send_packet(PS_UPIMAGE, NULL, 0));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
}

static esp_err_t as608_downimage(void)
{
    CHECK(as608_send_packet(PS_DOWNIMAGE, NULL, 0));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
}

static esp_err_t as608_upchar(uint8_t buffer_id)
{
    CHECK(as608_send_packet(PS_UPCHAR, &buffer_id, sizeof(buffer_id)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
}

static esp_err_t as608_downchar(uint8_t buffer_id)
{
    CHECK(as608_send_packet(PS_DOWNCHAR, &buffer_id, sizeof(buffer_id)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
}

static esp_err_t as608_loadchar(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t data[3];
    data[0] = buffer_id;
    put_u16(&data[1], page_id);
    CHECK(as608_send_packet(PS_LOADCHAR, data, sizeof(data)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
}

static esp_err_t as608_empty(void)
{
    CHECK(as608_send_packet(PS_EMPTY, NULL, 0));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
}

static esp_err_t as608_get_image(void)
{
    CHECK(as608_send_packet(PS_GETIMAGE, NULL, 0));
    vTaskDelay(pdMS_TO_TICKS(200));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
}

static esp_err_t as608_image2Tz(uint8_t buffer_id)
{
    CHECK(as608_send_packet(PS_GENCHAR, &buffer_id, sizeof(buffer_id)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
}

static esp_err_t as608_regModel(void)
{
    CHECK(as608_send_packet(PS_REGMODEL, NULL, 0));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
}

static esp_err_t as608_store(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t data[3];
    data[0] = buffer_id;
    put_u16(&data[1], page_id);
    CHECK(as608_send_packet(PS_STORECHAR, data, sizeof(data)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
}

static esp_err_t as608_search(uint8_t buffer_id, uint16_t start_page, uint16_t page_num, uint16_t *finger_id, uint16_t *match_score)
{
    uint8_t data[5];
    data[0] = buffer_id;
    put_u16(&data[1], start_page);
    put_u16(&data[3], page_num);
    CHECK(as608_send_packet(PS_SEARCH, data, sizeof(data)));
    uint8_t ack[16];
    CHECK(as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW));
    *finger_id = (uint16_t)((ack[10] << 8) | ack[11]);
    *match_score = (uint16_t)((ack[12] << 8) | ack[13]);
    return ESP_OK;
}

static esp_err_t as608_readindextable(uint8_t page, uint8_t *buffer)
{
    CHECK(as608_send_packet(PS_READINDEXTABLE, &page, sizeof(page)));
    uint8_t ack[44];
    CHECK(as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST));
    memcpy(buffer, &ack[10], 32);
    return ESP_OK;
}

static esp_err_t as608_match(void)
{
    CHECK(as608_send_packet(PS_MATCH, NULL, 0));
    uint8_t ack[14];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
}

static esp_err_t as608_genbinimage(uint8_t type)
{
    CHECK(as608_send_packet(PS_GENBINIMAGE, &type, sizeof(type)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
}

static esp_err_t as608_highspeedsearch(uint8_t buffer_id, uint16_t start_page, uint16_t page_num,
                                       uint16_t *finger_id, uint16_t *match_score)
{
    uint8_t data[5];
    data[0] = buffer_id;
    put_u16(&data[1], start_page);
    put_u16(&data[3], page_num);
    CHECK(as608_send_packet(PS_HIGHSPEEDSEARCH, data, sizeof(data)));
    uint8_t ack[16];
    CHECK(as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW));
    *finger_id = (uint16_t)((ack[10] << 8) | ack[11]);
    *match_score = (uint16_t)((ack[12] << 8) | ack[13]);
    return ESP_OK;
}

static esp_err_t as608_enroll(uint16_t *finger_id)
{
    CHECK(as608_send_packet(PS_ENROLL, NULL, 0));
    uint8_t ack[14];
    CHECK(as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW));
    *finger_id = (uint16_t)((ack[10] << 8) | ack[11]);
    return ESP_OK;
}

static uint16_t as608_find_empty_id(void)
{
    uint8_t table[32];
    esp_err_t ret = as608_readindextable(0, table);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Error in as608_readindextable: %s", esp_err_to_name(ret));
        return 0xFFFF;
    }

    for (int i = 0; i < 32; ++i)
    {
        for (int j = 0; j < 8; ++j)
        {
            if ((table[i] & (1 << j)) == 0)
            {
                return (uint16_t)(i * 8 + j);
            }
        }
    }
    ESP_LOGE(TAG, "No empty slot available");
    return 0xFFFF;
}

void as608_init(void)
{
    as608_uart_init();

    uint8_t tmp = (uint8_t)(AS608_BAUD_SETTTING / 9600);
    esp_err_t ret = as608_setsyspara(0x04, tmp);
    if (ret != ESP_OK)
    {
        ret = as608_auto_baudset(AS608_BAUD_SETTTING);
        if (ret != ESP_OK)
        {
            return;
        }
    }
    tmp = (uint8_t)AS608_SEC_LEVEL;
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_setsyspara(0x05, tmp);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set security level: %d", AS608_SEC_LEVEL);
        ESP_LOGE(TAG, "UART write failed: %s", esp_err_to_name(ret));
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_setaddress(AS608_ADDR);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set device address: 0x%08" PRIX32, (unsigned long)(uint32_t)AS608_ADDR);
        return;
    }
    tmp = (uint8_t)AS608_DATA_PACKET_SIZE;
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_setsyspara(0x06, tmp);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to set data packet size: %d", AS608_DATA_PACKET_SIZE);
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_readsyspara();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to read system parameters");
        return;
    }
    ESP_LOGW(TAG, "Status request: 0x%04" PRIX16, sys_param.status_req);
    ESP_LOGW(TAG, "System identifier code: 0x%04" PRIX16, sys_param.sys_iden_code);
    ESP_LOGW(TAG, "Number of fingerprints in library: %" PRIu16, sys_param.finger_lib_size);
    ESP_LOGW(TAG, "Security level: %" PRIu16, sys_param.sec_level);
    ESP_LOGW(TAG, "Device address: 0x%08" PRIX32, sys_param.dev_address);
    ESP_LOGW(TAG, "Data packet size: %" PRIu16, sys_param.data_pac_size);
    ESP_LOGW(TAG, "Baudrate (N): %" PRIu16 " (baud = %" PRIu32 ")", sys_param.bau_set, (uint32_t)(9600 * sys_param.bau_set));
}

esp_err_t as608_do_enroll(uint16_t *id_out)
{
    esp_err_t ret;
    uint16_t finger_id;

    ESP_LOGW(TAG, "Place finger for the first scan");
    if ((ret = as608_get_image()) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during get_image (first scan): %s", esp_err_to_name(ret));
        return ret;
    }
    if ((ret = as608_image2Tz(1)) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during image2Tz(slot=1): %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGW(TAG, "Place finger for the second scan");
    if ((ret = as608_get_image()) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during get_image (second scan): %s", esp_err_to_name(ret));
        return ret;
    }
    if ((ret = as608_image2Tz(2)) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during image2Tz(slot=2): %s", esp_err_to_name(ret));
        return ret;
    }

    if ((ret = as608_regModel()) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during regModel: %s", esp_err_to_name(ret));
        return ret;
    }

    finger_id = as608_find_empty_id();
    if (finger_id == 0xFFFF)
    {
        return ESP_FAIL;
    }
    if ((ret = as608_store(1, finger_id)) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error storing fingerprint id=%u: %s", finger_id, esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGW(TAG, "Enroll success, saved id=%d", finger_id);
    *id_out = finger_id;
    return ESP_OK;
}

esp_err_t as608_do_search(finger_data_t *out)
{
    uint16_t id, score;
    esp_err_t ret;

    ESP_LOGW(TAG, "Place finger to search");
    if ((ret = as608_get_image()) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during get_image: %s", esp_err_to_name(ret));
        return ret;
    }

    if ((ret = as608_image2Tz(1)) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during image2Tz(slot=1): %s", esp_err_to_name(ret));
        return ret;
    }

    if ((ret = as608_search(1, 0, AS608_MAX_SEARCH, &id, &score)) != ESP_OK)
    {
        ESP_LOGE(TAG, "Error during search: %s", esp_err_to_name(ret));
        return ret;
    }

    out->id = id;
    out->score = score;
    ESP_LOGW(TAG, "Fingerprint found: id=%d, score=%d", id, score);

    return ESP_OK;
}

esp_err_t as608_do_empty(void)
{
    esp_err_t ret = as608_empty();
    if (ret == ESP_OK)
        ESP_LOGW(TAG, "All fingerprints have been deleted");
    return ret;
}

static esp_err_t as608_delete_char(uint16_t finger_id)
{
    uint8_t data[4];
    put_u16(&data[0], finger_id); // Finger ID (2 bytes)
    put_u16(&data[2], 1);         // Count = 1 finger (2 bytes)

    CHECK(as608_send_packet(PS_DELETECHAR, data, sizeof(data)));
    uint8_t ack[12];
    return as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
}

esp_err_t as608_delete_finger(uint16_t finger_id)
{
    esp_err_t ret = as608_delete_char(finger_id);
    if (ret == ESP_OK)
        ESP_LOGI(TAG, "Fingerprint ID %d deleted successfully", finger_id);
    else
        ESP_LOGE(TAG, "Failed to delete fingerprint ID %d", finger_id);
    return ret;
}

#include "as608.h"
#include "driver/uart.h"
#include <string.h>
#include "esp_timer.h"
#include "esp_log.h"
#include <inttypes.h>
#include "esp_mac.h"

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
#define PS_UPCHAR 0X08
#define PS_DOWNCHAR 0X09
#define PS_UPIMAGE 0X0A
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
#define PS_READINFPAGE 0X16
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

static uart_port_t as608_uart = AS608_UART;

static as608_sys_para sys_param;

static const char *TAG = "AS608";

static void log_as608_error(uint8_t code)
{
    switch (code)
    {
    case 0x00:
        ESP_LOGW(TAG, "Lenh thuc hien thanh cong");
        break;
    case 0x01:
        ESP_LOGE(TAG, "Loi nhan goi du lieu");
        break;
    case 0x02:
        ESP_LOGE(TAG, "Khong tim thay ngon tay");
        break;
    case 0x03:
        ESP_LOGE(TAG, "Khong ghi duoc anh vao RAM");
        break;
    case 0x04:
        ESP_LOGE(TAG, "Anh qua nho khong co dac trung");
        break;
    case 0x05:
        ESP_LOGE(TAG, "Anh qua lon hoac qua nho nen khong co dac trung");
        break;
    case 0x06:
        ESP_LOGE(TAG, "Anh chi co nhieu qua lon nen khong co dac trung");
        break;
    case 0x07:
        ESP_LOGE(TAG, "Anh chi co nhieu qua nho nen khong co dac trung");
        break;
    case 0x08:
        ESP_LOGE(TAG, "Khong khop nhau");
        break;
    case 0x09:
        ESP_LOGE(TAG, "Khong tim thay mau");
        break;
    case 0x0A:
        ESP_LOGE(TAG, "Hop mau that bai");
        break;
    case 0x0B:
        ESP_LOGE(TAG, "Dia chi PageID vuot qua gioi han");
        break;
    case 0x0C:
        ESP_LOGE(TAG, "Khong doc duoc mau tu bo nho");
        break;
    case 0x0D:
        ESP_LOGE(TAG, "Khong doc duoc mau tu flash");
        break;
    case 0x0E:
        ESP_LOGE(TAG, "Tai dac trung len that bai");
        break;
    case 0x0F:
        ESP_LOGE(TAG, "Tai anh len that bai");
        break;
    case 0x10:
        ESP_LOGE(TAG, "Xoa mau that bai");
        break;
    case 0x11:
        ESP_LOGE(TAG, "Xoa toan bo thu vien that bai");
        break;
    case 0x12:
        ESP_LOGE(TAG, "Cam bien khong phan ung");
        break;
    case 0x13:
        ESP_LOGE(TAG, "Khong co anh hop le");
        break;
    case 0x14:
        ESP_LOGE(TAG, "He thong loi bo nho");
        break;
    case 0x15:
        ESP_LOGE(TAG, "Khu vuc khong co anh hop le hoac chat luong anh khong dat");
        break;
    case 0x16:
        ESP_LOGE(TAG, "Loi xac thuc mat khau");
        break;
    case 0x17:
        ESP_LOGE(TAG, "Khong the ghi vao vi tri do loi di chuyen");
        break;
    case 0x18:
        ESP_LOGE(TAG, "Loi khi ghi vao flash");
        break;
    case 0x19:
        ESP_LOGE(TAG, "Loi khi doc tu flash");
        break;
    case 0x1A:
        ESP_LOGE(TAG, "Lenh dieu khien khong hop le");
        break;
    case 0x1B:
        ESP_LOGE(TAG, "Lenh khong duoc ho tro");
        break;
    case 0x1C:
        ESP_LOGE(TAG, "Sai tham so lenh");
        break;
    case 0x1D:
        ESP_LOGE(TAG, "Loi khi ghi du lieu vao flash");
        break;
    case 0x1E:
        ESP_LOGE(TAG, "Loi khi doc du lieu tu flash");
        break;
    case 0x1F:
        ESP_LOGE(TAG, "Sai kich thuoc flash");
        break;
    case 0xF0:
        ESP_LOGE(TAG, "Loi khi ghi vao flash do qua thoi gian");
        break;
    case 0xF1:
        ESP_LOGE(TAG, "Loi khi ghi vao flash do sai kich thuoc");
        break;
    case 0xF2:
        ESP_LOGE(TAG, "Loi khi ghi vao flash do loi xoa");
        break;
    case 0xF3:
        ESP_LOGE(TAG, "Loi khi ghi vao flash do mat du lieu");
        break;
    case 0xF4:
        ESP_LOGE(TAG, "Loi khi doc flash do du lieu khong dung");
        break;
    case 0xF5:
        ESP_LOGE(TAG, "Loi khi doc flash do sai dia chi");
        break;
    case 0xF6:
        ESP_LOGE(TAG, "Loi khi doc flash do sai thong tin");
        break;
    case 0xF7:
        ESP_LOGE(TAG, "Loi khi doc flash do khong ton tai");
        break;
    case 0xF8:
        ESP_LOGE(TAG, "Dang ky that bai");
        break;
    case 0xF9:
        ESP_LOGE(TAG, "Loi khong xac dinh");
        break;
    default:
        ESP_LOGE(TAG, "Ma loi khong xac dinh: 0x%02X", code);
        break;
    }
}

static esp_err_t as608_send_packet(uint8_t cmd, const uint8_t *data, uint16_t data_len)
{
    uint8_t packet[AS608_MAX_PACKET_LEN];
    int index = 0;
    packet[index++] = (AS608_START_CODE >> 8) & 0xFF;
    packet[index++] = AS608_START_CODE & 0xFF;
    packet[index++] = (AS608_ADDR >> 24) & 0xFF;
    packet[index++] = (AS608_ADDR >> 16) & 0xFF;
    packet[index++] = (AS608_ADDR >> 8) & 0xFF;
    packet[index++] = AS608_ADDR & 0xFF;
    packet[index++] = AS608_PACKET_CMD;
    uint16_t packet_len = data_len + 3;
    packet[index++] = (packet_len >> 8) & 0xFF;
    packet[index++] = packet_len & 0xFF;
    packet[index++] = cmd;
    if (data_len > 0 && data != NULL)
    {
        memcpy(&packet[index], data, data_len);
        index += data_len;
    }
    uint16_t checksum = 0;
    for (int i = 6; i < index; i++)
    {
        checksum += packet[i];
    }
    packet[index++] = (checksum >> 8) & 0xFF;
    packet[index++] = checksum & 0xFF;
    ESP_LOG_BUFFER_HEXDUMP(TAG, packet, index, ESP_LOG_INFO);
    if (uart_write_bytes(as608_uart, packet, index) == -1)
        return ESP_FAIL;
    return ESP_OK;
}

static esp_err_t as608_receive_ack(uint8_t *buffer, size_t buf_len, uint32_t timeout_ms)
{
    int total_len = 0;
    uint32_t start = esp_timer_get_time() / 1000;
    while ((esp_timer_get_time() / 1000 - start) < timeout_ms)
    {
        int len = uart_read_bytes(as608_uart, buffer + total_len, buf_len - total_len, 50 / portTICK_PERIOD_MS);
        if (len > 0)
        {
            total_len += len;
        }
        if (total_len >= 12)
        {
            if (buffer[0] != 0xEF || buffer[1] != 0x01)
            {
                ESP_LOGE(TAG, "Sai header: 0x%02X 0x%02X", buffer[0], buffer[1]);
                return ESP_FAIL;
            }
            log_as608_error(buffer[9]);
            if (buffer[6] != AS608_PACKET_ACK || buffer[9] != 0x00)
            {
                return ESP_FAIL;
            }
            uint16_t packet_len = (buffer[7] << 8) | buffer[8];
            if (total_len < packet_len + 9)
            {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            uint16_t checksum = 0;
            for (int i = 6; i < 9 + (int)packet_len - 2; i++)
            {
                checksum += buffer[i];
            }
            uint16_t recv_checksum = (buffer[9 + packet_len - 2] << 8) | buffer[9 + packet_len - 1];
            if (checksum != recv_checksum)
            {
                ESP_LOGE(TAG, "Loi checksum: tinh=0x%04" PRIX16 ", nhan=0x%04" PRIX16, checksum, recv_checksum);
                return ESP_FAIL;
            }
            ESP_LOGI(TAG, "Nhan goi thanh cong, len = %d", total_len);
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOG_BUFFER_HEXDUMP(TAG, buffer, total_len, ESP_LOG_INFO);
    return ESP_ERR_TIMEOUT;
}

static esp_err_t as608_setaddress(uint32_t address)
{
    uint8_t data[4];
    data[0] = (address >> 24) & 0xFF;
    data[1] = (address >> 16) & 0xFF;
    data[2] = (address >> 8) & 0xFF;
    data[3] = address & 0xFF;
    esp_err_t ret = as608_send_packet(PS_SETCHIPADDR, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

static esp_err_t as608_setsyspara(uint8_t num, uint8_t contents)
{
    uint8_t data[2];
    data[0] = num;
    data[1] = contents;
    esp_err_t ret = as608_send_packet(PS_WRITEREG, data, 2);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

static esp_err_t as608_readsyspara(void)
{
    esp_err_t ret = as608_send_packet(PS_READSYSPARA, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[28];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    sys_param.status_req = ((uint16_t)ack[10] << 8) | ack[11];
    sys_param.sys_iden_code = ((uint16_t)ack[12] << 8) | ack[13];
    sys_param.finger_lib_size = ((uint16_t)ack[14] << 8) | ack[15];
    sys_param.sec_level = ((uint16_t)ack[16] << 8) | ack[17];
    sys_param.dev_address = ((uint32_t)ack[18] << 24) | ((uint32_t)ack[19] << 16) | ((uint32_t)ack[20] << 8) | ack[21];
    sys_param.data_pac_size = ((uint16_t)ack[22] << 8) | ack[23];
    sys_param.bau_set = ((uint16_t)ack[24] << 8) | ack[25];
    return ESP_OK;
}

static esp_err_t as608_auto_baudset(int bau_set)
{
    uint8_t as608_bau = (uint8_t)(bau_set / 9600);
    int tmp;
    esp_err_t ret;
    for (int i = 0; i < 12; i++)
    {
        tmp = (i + 1) * 9600;
        uart_set_baudrate(as608_uart, tmp);
        ret = as608_setsyspara(0x04, as608_bau);
        if (ret == ESP_OK)
        {
            ESP_LOGI(TAG, "Da dat thanh cong baudrate moi: %d", tmp);
            uart_set_baudrate(as608_uart, bau_set);
            return ESP_OK;
        }
        else
        {
            ESP_LOGI(TAG, "Thu baudrate %d that bai, tiep tuc thu...", tmp);
            vTaskDelay(pdMS_TO_TICKS(300));
        }
    }
    ESP_LOGE(TAG, "Khong tim duoc baudrate phu hop sau 12 lan thu");
    return ESP_FAIL;
}

void as608_init(int sec_level, uint32_t dev_address, int data_packet_size, int bau_set)
{
    uint8_t tmp = (uint8_t)(bau_set / 9600);
    esp_err_t ret = as608_setsyspara(0x04, tmp);
    if (ret != ESP_OK)
    {
        ret = as608_auto_baudset(bau_set);
        if (ret != ESP_OK)
        {
            return;
        }
    }
    tmp = (uint8_t)sec_level;
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_setsyspara(0x05, tmp);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Khong the dat muc bao mat: %d", sec_level);
        ESP_LOGE(TAG, "UART write failed: %s", esp_err_to_name(ret));
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_setaddress(dev_address);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Khong the dat dia chi: 0x%08" PRIX32, dev_address);
        return;
    }
    tmp = (uint8_t)data_packet_size;
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_setsyspara(0x06, tmp);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Khong the dat kich thuoc goi du lieu: %d", data_packet_size);
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
    ret = as608_readsyspara();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Khong the doc thong so he thong");
        return;
    }
    ESP_LOGW(TAG, "Trang thai yeu cau: 0x%04" PRIX16, sys_param.status_req);
    ESP_LOGW(TAG, "Ma he thong: 0x%04" PRIX16, sys_param.sys_iden_code);
    ESP_LOGW(TAG, "So luong van tay trong thu vien: %" PRIu16, sys_param.finger_lib_size);
    ESP_LOGW(TAG, "Muc bao mat: %" PRIu16, sys_param.sec_level);
    ESP_LOGW(TAG, "Dia chi thiet bi: 0x%08" PRIX32, sys_param.dev_address);
    ESP_LOGW(TAG, "Kich thuoc goi du lieu: %" PRIu16, sys_param.data_pac_size);
    ESP_LOGW(TAG, "Baudrate (N): %" PRIu16 " (baud = %" PRIu32 ")", sys_param.bau_set, (uint32_t)(9600 * sys_param.bau_set));
}

esp_err_t as608_vfypwd(uint32_t pass)
{
    uint8_t data[4];
    data[0] = (pass >> 24) & 0xFF;
    data[1] = (pass >> 16) & 0xFF;
    data[2] = (pass >> 8) & 0xFF;
    data[3] = pass & 0xFF;
    esp_err_t ret = as608_send_packet(PS_VFYPWD, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_setpwd(uint32_t pass)
{
    uint8_t data[4];
    data[0] = (pass >> 24) & 0xFF;
    data[1] = (pass >> 16) & 0xFF;
    data[2] = (pass >> 8) & 0xFF;
    data[3] = pass & 0xFF;
    esp_err_t ret = as608_send_packet(PS_SETPWD, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[11];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_control(uint8_t code)
{
    uint8_t data = code;
    esp_err_t ret = as608_send_packet(PS_PORT_CONTROL, &data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_templeteNum(uint16_t *n)
{
    esp_err_t ret = as608_send_packet(PS_VALIDTEMPLETENUM, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[14];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    *n = ((uint16_t)ack[10] << 8) | ack[11];
    return ESP_OK;
}

// esp_err_t as608_autosearch(uint8_t time, uint16_t start_bit, uint16_t quantity, uint16_t *page_id, uint16_t *match_score)
// {
//     uint8_t data[5];
//     data[0] = time;
//     data[1] = (start_bit >> 8) & 0xFF;
//     data[2] = start_bit & 0xFF;
//     data[3] = (quantity >> 8) & 0xFF;
//     data[4] = quantity & 0xFF;
//     esp_err_t ret = as608_send_packet(0x32, data, 5);
//     if (ret != ESP_OK)
//         return ret;
//     uint8_t ack[16];
//     ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
//     if (ret == ESP_OK)
//     {
//         *page_id = ((uint16_t)ack[10] << 8) | ack[11];
//         *match_score = ((uint16_t)ack[12] << 8) | ack[13];
//         return ESP_OK;
//     }
//     return ESP_FAIL;
// }

esp_err_t as608_gr_identify(uint16_t *page_id, uint16_t *match_score)
{
    esp_err_t ret = as608_send_packet(PS_IDENTIFY, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[16];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    *page_id = ((uint16_t)ack[10] << 8) | ack[11];
    *match_score = ((uint16_t)ack[12] << 8) | ack[13];
    return ESP_OK;
}

esp_err_t as608_upimage(void)
{
    esp_err_t ret = as608_send_packet(PS_UPIMAGE, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_downimage(void)
{
    esp_err_t ret = as608_send_packet(PS_DOWNIMAGE, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_upchar(uint8_t buffer_id)
{
    uint8_t data = buffer_id;
    esp_err_t ret = as608_send_packet(PS_UPCHAR, &data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_downchar(uint8_t buffer_id)
{
    uint8_t data = buffer_id;
    esp_err_t ret = as608_send_packet(PS_DOWNCHAR, &data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_VERY_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_loadchar(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t data[3];
    data[0] = buffer_id;
    data[1] = (page_id >> 8) & 0xFF;
    data[2] = page_id & 0xFF;
    esp_err_t ret = as608_send_packet(PS_LOADCHAR, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_deletchar(uint16_t page_id, uint16_t num)
{
    uint8_t data[4];
    data[0] = (page_id >> 8) & 0xFF;
    data[1] = page_id & 0xFF;
    data[2] = (num >> 8) & 0xFF;
    data[3] = num & 0xFF;
    esp_err_t ret = as608_send_packet(PS_DELETECHAR, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_empty(void)
{
    esp_err_t ret = as608_send_packet(0x0D, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t   as608_get_image(void)
{
    esp_err_t ret = as608_send_packet(0x01, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    vTaskDelay(pdMS_TO_TICKS(200));
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_image2Tz(uint8_t buffer_id)
{
    uint8_t data;
    data = buffer_id;
    esp_err_t ret = as608_send_packet(0x02, &data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_regModel(void)
{
    esp_err_t ret = as608_send_packet(0x05, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_store(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t data[3];
    data[0] = buffer_id;
    data[1] = (page_id >> 8) & 0xFF;
    data[2] = page_id & 0xFF;
    esp_err_t ret = as608_send_packet(PS_STORECHAR, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_search(uint8_t buffer_id, uint16_t start_page, uint16_t page_num, uint16_t *finger_id, uint16_t *match_score)
{
    uint8_t data[5];
    data[0] = buffer_id;
    data[1] = (start_page >> 8) & 0xFF;
    data[2] = start_page & 0xFF;
    data[3] = (page_num >> 8) & 0xFF;
    data[4] = page_num & 0xFF;
    esp_err_t ret = as608_send_packet(PS_SEARCH, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[16];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    *finger_id = ((uint16_t)ack[10] << 8) | ack[11];
    *match_score = ((uint16_t)ack[12] << 8) | ack[13];
    return ESP_OK;
}

esp_err_t as608_readindextable(uint8_t page, uint8_t *buffer)
{
    uint8_t data = page;
    esp_err_t ret = as608_send_packet(PS_READINDEXTABLE, &data, sizeof(data));
    if (ret != ESP_OK)
    {
        return ret;
    }
    uint8_t ack[44];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_FAST);
    if (ret != ESP_OK)
    {
        return ret;
    }
    memcpy(buffer, &ack[10], 32);
    return ESP_OK;
}

esp_err_t as608_match(void)
{
    esp_err_t ret = as608_send_packet(PS_MATCH, NULL, 0);
    if (ret != ESP_OK)
    {
        return ret;
    }
    uint8_t ack[14];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t as608_genbinimage(uint8_t type)
{
    uint8_t data = type;
    esp_err_t ret = as608_send_packet(PS_GENBINIMAGE, &data, sizeof(data));
    if (ret != ESP_OK)
    {
        return ret;
    }
    uint8_t ack[12];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_MEDIUM);
    if (ret != ESP_OK)
    {
        return ret;
    }
    return ESP_OK;
}

esp_err_t ads608_highspeedsearch(uint8_t buffer_id, uint16_t start_page, uint16_t page_num, uint16_t *finger_id, uint16_t *match_score)
{
    uint8_t data[5];
    data[0] = buffer_id;
    data[1] = (start_page >> 8) & 0xFF;
    data[2] = start_page & 0xFF;
    data[3] = (page_num >> 8) & 0xFF;
    data[4] = page_num & 0xFF;
    esp_err_t ret = as608_send_packet(PS_HIGHSPEEDSEARCH, data, sizeof(data));
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[16];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    *finger_id = ((uint16_t)ack[10] << 8) | ack[11];
    *match_score = ((uint16_t)ack[12] << 8) | ack[13];
    return ESP_OK;
}

esp_err_t as608_enroll(uint16_t *finger_id)
{
    esp_err_t ret = as608_send_packet(PS_ENROLL, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[14];
    ret = as608_receive_ack(ack, sizeof(ack), AS608_TIMEOUT_SLOW);
    if (ret != ESP_OK)
    {
        return ret;
    }
    *finger_id = ((uint16_t)ack[10] << 8) | ack[11];
    return ESP_OK;
}

uint16_t as608_find_empty_id(void)
{
    uint8_t table[32];
    esp_err_t ret = as608_readindextable(0, table);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Loi doc bang");
        return 0xFFFF;
    }
    for (int i = 0; i < 32; i++)
    {
        for (int j = 0; j < 8; j++)
        {
            if ((table[i] & (1 << j)) == 0)
            {
                return i * 8 + j;
            }
        }
    }
    ESP_LOGE(TAG, "Loi ko co cai nao trong");
    return 0xFFFF;
}

#include "as608.h"
#include "conversion.h"
#include <stdint.h>
#include <stdlib.h>

#define AS608_OK 0x00
#define AS608_START_CODE 0xEF01
#define AS608_ADDR 0xFFFFFFFF
#define AS608_PACKET_CMD 0x01
#define AS608_PACKET_ACK 0x07
#define AS608_MAX_PACKET_LEN 64
#define AS608_UART UART_NUM_2
#define TAG "AS608"

static uart_port_t as608_uart = AS608_UART;

static esp_err_t as608_send_packet(uint8_t cmd, const uint8_t* data, uint16_t data_len)
{
    uint8_t packet[AS608_MAX_PACKET_LEN];
    int index = 0;

    uint8_t* start_code = uint16_to_bytes(AS608_START_CODE);
    packet[index++] = start_code[0];
    packet[index++] = start_code[1];
    free(start_code);
    start_code = NULL;

    uint8_t* addr = uint32_to_bytes(AS608_ADDR);
    packet[index++] = addr[0];
    packet[index++] = addr[1];
    packet[index++] = addr[2];
    packet[index++] = addr[3];
    free(addr);
    addr = NULL;

    packet[index++] = AS608_PACKET_CMD;

    uint8_t* packet_len = uint16_to_bytes(data_len + 3);
    packet[index++] = packet_len[0];
    packet[index++] = packet_len[1];
    packet[index++] = cmd;
    free(packet_len);
    packet_len = NULL;

    if (data_len > 0 && data != NULL) {
        memcpy(&packet[index], data, data_len);
        index += data_len;
    }
    uint16_t checksum = 0;
    for (int i = 6; i < index; i++) {
        checksum += packet[i];
    }

    uint8_t* checksum_pack = uint16_to_bytes(checksum);
    packet[index++] = checksum_pack[0];
    packet[index++] = checksum_pack[1];
    free(checksum_pack);
    checksum_pack = NULL;

    ESP_LOG_BUFFER_HEXDUMP(TAG, packet, index, ESP_LOG_INFO);
    if (uart_write_bytes(as608_uart, packet, index) == -1)
        return ESP_FAIL;
    return ESP_OK;
}

static esp_err_t as608_receive_ack(uint8_t* buffer, size_t buf_len, uint32_t timeout_ms)
{
    int total_len = 0;
    uint32_t t_start = esp_timer_get_time() / 1000;

    while ((esp_timer_get_time() / 1000 - t_start) < timeout_ms) {
        total_len = uart_read_bytes(as608_uart, buffer, buf_len, timeout_ms / portTICK_PERIOD_MS);
        if (total_len >= 12) {
            if (buffer[0] != 0xEF || buffer[1] != 0x01)
                return ESP_FAIL;
            if (buffer[6] != AS608_PACKET_ACK)
                return ESP_FAIL;

            uint16_t length = (buffer[7] << 8) | buffer[8];
            if (total_len < 9 + length)
                continue; // chưa đủ gói đầy đủ

            // kiểm tra checksum
            uint16_t checksum = buffer[6];
            for (int i = 7; i < 9 + length - 2; i++) {
                checksum += buffer[i];
            }
            uint16_t recv_sum = (buffer[9 + length - 2] << 8) | buffer[9 + length - 1];
            if (checksum != recv_sum) {
                ESP_LOGW(TAG, "Checksum sai: tính=0x%04X, nhận=0x%04X", checksum, recv_sum);
                return ESP_FAIL;
            }

            return ESP_OK;
        }
    }
    ESP_LOG_BUFFER_HEXDUMP(TAG, buffer, total_len, ESP_LOG_INFO);
    return ESP_ERR_TIMEOUT;
}

static void log_as608_error(uint8_t code)
{
    switch (code) {
    case 0x01:
        ESP_LOGW(TAG, "❌ Error: Receiving package error (0x01)");
        break;
    case 0x02:
        ESP_LOGW(TAG, "❌ Error: No finger detected (0x02)");
        break;
    case 0x03:
        ESP_LOGW(TAG, "❌ Error: Enrollment failed (0x03)");
        break;
    case 0x06:
        ESP_LOGW(TAG, "❌ Error: Image too messy (0x06)");
        break;
    case 0x07:
        ESP_LOGW(TAG, "❌ Error: Too few features (0x07)");
        break;
    case 0x08:
        ESP_LOGW(TAG, "❌ Error: Finger doesn't match (0x08)");
        break;
    case 0x09:
        ESP_LOGW(TAG, "❌ Error: No matching template (0x09)");
        break;
    case 0x0A:
        ESP_LOGW(TAG, "❌ Error: Merge failed (0x0A)");
        break;
    case 0x0B:
        ESP_LOGW(TAG, "❌ Error: PageID out of range (0x0B)");
        break;
    case 0x0C:
        ESP_LOGW(TAG, "❌ Error: Flash write failed (0x0C)");
        break;
    case 0x0D:
        ESP_LOGW(TAG, "❌ Error: Read template failed (0x0D)");
        break;
    case 0x0E:
        ESP_LOGW(TAG, "❌ Error: Upload feature failed (0x0E)");
        break;
    case 0x0F:
        ESP_LOGW(TAG, "❌ Error: Upload image failed (0x0F)");
        break;
    case 0x10:
        ESP_LOGW(TAG, "❌ Error: Delete template failed (0x10)");
        break;
    case 0x11:
        ESP_LOGW(TAG, "❌ Error: Clear library failed (0x11)");
        break;
    case 0x18:
        ESP_LOGW(TAG, "❌ Error: Flash write error (0x18)");
        break;
    default:
        ESP_LOGW(TAG, "❌ Unknown error code: 0x%02X", code);
        break;
    }
}

esp_err_t as608_get_image(void)
{
    esp_err_t ret = as608_send_packet(0x01, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[64];
    ret = as608_receive_ack(ack, sizeof(ack), 1000);
    if (ret != ESP_OK)
        return ret;
    if (ack[6] == AS608_PACKET_ACK && ack[9] == 0x00)
        return ESP_OK;
    log_as608_error(ack[9]);
    return ESP_FAIL;
}

esp_err_t as608_image2Tz(uint8_t buffer_id)
{
    esp_err_t ret = as608_send_packet(0x02, &buffer_id, 1);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[64];
    ret = as608_receive_ack(ack, sizeof(ack), 1000);
    if (ret != ESP_OK)
        return ret;
    if (ack[6] == AS608_PACKET_ACK && ack[9] == 0x00)
        return ESP_OK;
    log_as608_error(ack[9]);
    return ESP_FAIL;
}

esp_err_t as608_regModel(void)
{
    esp_err_t ret = as608_send_packet(0x05, NULL, 0);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[64];
    ret = as608_receive_ack(ack, sizeof(ack), 1000);
    if (ret != ESP_OK)
        return ret;
    if (ack[6] == AS608_PACKET_ACK && ack[9] == 0x00)
        return ESP_OK;
    log_as608_error(ack[9]);
    return ESP_FAIL;
}

esp_err_t as608_store(uint16_t page_id)
{
    uint8_t data[3];
    data[0] = 0x01; // Buffer ID = CharBuffer1
    data[1] = (page_id >> 8) & 0xFF;
    data[2] = page_id & 0xFF;
    esp_err_t ret = as608_send_packet(0x06, data, 3);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[64];
    ret = as608_receive_ack(ack, sizeof(ack), 1000);
    if (ret != ESP_OK)
        return ret;
    if (ack[6] == AS608_PACKET_ACK && ack[9] == 0x00)
        return ESP_OK;
    log_as608_error(ack[9]);
    return ESP_FAIL;
}

esp_err_t as608_search(uint16_t* finger_id, uint16_t* match_score)
{
    uint8_t data[5] = { 0x01, 0x00, 0x00, 0x00, 0xA1 }; // Buffer1, start=0, count=0x00A1
    esp_err_t ret = as608_send_packet(0x04, data, 5);
    if (ret != ESP_OK)
        return ret;
    uint8_t ack[20];
    ret = as608_receive_ack(ack, sizeof(ack), 1000);
    if (ret != ESP_OK)
        return ret;
    if (ack[6] != AS608_PACKET_ACK || ack[9] != 0x00) {
        log_as608_error(ack[9]);
        return ESP_FAIL;
    }
    *finger_id = ((uint16_t)ack[10] << 8) | ack[11];
    *match_score = ((uint16_t)ack[64] << 8) | ack[13];
    return ESP_OK;
}

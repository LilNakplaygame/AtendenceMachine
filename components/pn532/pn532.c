/**
 * @file     pn532.h
 * @author   D. Braun
 * @license  MIT (see license.txt)
 * This is a PN532 Driver for the ESP32 family and IDF 5.3 for NXP's PN532 NFC/13.56MHz RFID Transceiver.
 * This component is inspired the Adafruit library.
 */

#include <string.h>
#include "esp_log.h"
#include "esp_err.h"

#include <pn532.h>

static const char TAG[] = "PN532";

const uint8_t pn532response_firmwarevers[] = {0x00, 0xFF, 0x06, 0xFA, 0xD5, 0x03};

static uint8_t pn532_inListedTag; // Tg number of inlisted tag.

// #define CONFIG_PN532DEBUG

#define PN532_COMMAND_BUFFER_LEN 64
uint8_t pn532_packetbuffer[PN532_COMMAND_BUFFER_LEN];

esp_err_t pn532_get_firmware_version(pn532_io_handle_t io_handle, uint32_t *fw_version)
{
    esp_err_t err;

    if (io_handle == NULL || io_handle->driver_data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    pn532_packetbuffer[0] = PN532_COMMAND_GETFIRMWAREVERSION;

    err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 1, PN532_WRITE_TIMEOUT);
    if (ESP_OK != err)
    {
        return err;
    }

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "pn532_get_firmware_version(): Waiting for IRQ/ready");
#endif
    err = pn532_wait_ready(io_handle, 100);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "pn532_get_firmware_version(): Timeout occurred");
#endif
        return err;
    }

    // read data packet
    err = pn532_read_data(io_handle, pn532_packetbuffer, 12, PN532_READ_TIMEOUT);
    if (ESP_OK != err)
        return err;

    // check some basic stuff
    if (0 != memcmp(pn532_packetbuffer + 1, pn532response_firmwarevers, sizeof(pn532response_firmwarevers)))
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "pn532_get_firmware_version(): get firmware response invalid!");
#endif
        return ESP_FAIL;
    }

    int offset = 7;
    *fw_version = pn532_packetbuffer[offset++] << 24;
    *fw_version |= pn532_packetbuffer[offset++] << 16;
    *fw_version |= pn532_packetbuffer[offset++] << 8;
    *fw_version |= pn532_packetbuffer[offset];

    return ESP_OK;
}

esp_err_t pn532_set_passive_activation_retries(pn532_io_handle_t io_handle, uint8_t maxRetries)
{
    pn532_packetbuffer[0] = PN532_COMMAND_RFCONFIGURATION;
    pn532_packetbuffer[1] = 5;    // Config item 5 (MaxRetries)
    pn532_packetbuffer[2] = 0xFF; // MxRtyATR (default = 0xFF)
    pn532_packetbuffer[3] = 0x01; // MxRtyPSL (default = 0x01)
    pn532_packetbuffer[4] = maxRetries;

#ifdef CONFIG_MIFAREDEBUG
    ESP_LOGI(TAG, "pn532_set_passive_activation_retries(): Setting MxRtyPassiveActivation to %d", maxRetries);
#endif

    return pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 5, PN532_WRITE_TIMEOUT);
}

esp_err_t pn532_read_passive_target_id(pn532_io_handle_t io_handle,
                                       uint8_t baud_rate_and_card_type,
                                       uint8_t *uid,
                                       uint8_t *uid_length,
                                       int32_t timeout)
{
    pn532_packetbuffer[0] = PN532_COMMAND_INLISTPASSIVETARGET;
    pn532_packetbuffer[1] = 1; // currently only support one card (PN532 can handle two cards)
    pn532_packetbuffer[2] = baud_rate_and_card_type;

    esp_err_t err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 3, PN532_WRITE_TIMEOUT);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "No card(s) read");
#endif
        return err;
    }

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "Waiting for IRQ (indicates card presence)");
#endif
    err = pn532_wait_ready(io_handle, timeout);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "PN532 not ready, timeout or error occurred");
#endif
        return err;
    }
    err = pn532_read_data(io_handle, pn532_packetbuffer, 32, timeout);
    if (ESP_OK != err)
        return err;

    /* ISO14443A card response should be in the following format:

     byte            Description
     -------------   ------------------------------------------
     b0..6           Frame header and preamble
     b7              Number of tags Found
     b8              Tag Number (only one used in this example)
     b9..10          SENS_RES
     b11             SEL_RES
     b12             NFCID Length
     b13..NFCIDLen   NFCID                                      */

#ifdef CONFIG_MIFAREDEBUG
    ESP_LOGI(TAG, "Found %d tags", pn532_packetbuffer[7]);
#endif
    if (pn532_packetbuffer[7] != 1)
        return ESP_FAIL;

#ifdef CONFIG_MIFAREDEBUG
    uint16_t sens_res = pn532_packetbuffer[9] << 8 | pn532_packetbuffer[10];

    ESP_LOGI(TAG, "ATQA: 0x%.2X", sens_res);
    ESP_LOGI(TAG, "SAK: 0x%.2X", pn532_packetbuffer[11]);
#endif

    /* Card appears to be Mifare Classic */
    *uid_length = pn532_packetbuffer[12];
#ifdef CONFIG_MIFAREDEBUG
    printf("UID:");
#endif
    for (uint8_t i = 0; i < pn532_packetbuffer[12]; i++)
    {
        uid[i] = pn532_packetbuffer[13 + i];
#ifdef CONFIG_MIFAREDEBUG
        printf(" 0x%.2X", uid[i]);
#endif
    }
#ifdef CONFIG_MIFAREDEBUG
    printf("\n");
#endif

    return ESP_OK;
}

esp_err_t pn532_in_data_exchange(pn532_io_handle_t io_handle,
                                 const uint8_t *send_buffer,
                                 uint8_t send_buffer_length,
                                 uint8_t *response,
                                 uint8_t *response_length)
{
    if (send_buffer_length > PN532_COMMAND_BUFFER_LEN - 2)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "APDU length too long for packet buffer");
#endif
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t i;
    pn532_packetbuffer[0] = PN532_COMMAND_INDATAEXCHANGE;
    pn532_packetbuffer[1] = pn532_inListedTag;
    for (i = 0; i < send_buffer_length; ++i)
    {
        pn532_packetbuffer[i + 2] = send_buffer[i];
    }

    esp_err_t err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, send_buffer_length + 2, PN532_WRITE_TIMEOUT);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "Could not send_buffer APDU");
#endif
        return err;
    }

    err = pn532_wait_ready(io_handle, 1000);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "Response never received for APDU ... timeout");
#endif
        return err;
    }

    err = pn532_read_data(io_handle, pn532_packetbuffer, sizeof(pn532_packetbuffer), PN532_READ_TIMEOUT);
    if (ESP_OK != err)
        return err;

    if (pn532_packetbuffer[0] == 0 && pn532_packetbuffer[1] == 0 && pn532_packetbuffer[2] == 0xff)
    {
        uint8_t length = pn532_packetbuffer[3];
        if (0 != ((pn532_packetbuffer[4] + length) & 0xFF))
        {
#ifdef CONFIG_PN532DEBUG
            ESP_LOGI(TAG, "Length check invalid 0x%02X 0x%02X", length, pn532_packetbuffer[4]);

#endif
            return ESP_FAIL;
        }
        if (pn532_packetbuffer[5] == PN532_PN532TOHOST && pn532_packetbuffer[6] == PN532_RESPONSE_INDATAEXCHANGE)
        {
            if ((pn532_packetbuffer[7] & 0x3f) != 0)
            {
#ifdef CONFIG_PN532DEBUG
                ESP_LOGI(TAG, "Status code indicates an error");
#endif
                return ESP_FAIL;
            }

            length -= 3;

            if (length > *response_length)
            {
                length = *response_length; // silent truncation...
            }

            for (i = 0; i < length; ++i)
            {
                response[i] = pn532_packetbuffer[8 + i];
            }
            *response_length = length;

            return ESP_OK;
        }
        else
        {
            ESP_LOGI(TAG, "Don't know how to handle this command: 0x%.2X", pn532_packetbuffer[6]);
            return ESP_FAIL;
        }
    }
    else
    {
        ESP_LOGI(TAG, "Preamble missing");
        return ESP_FAIL;
    }
}

esp_err_t pn532_in_list_passive_target(pn532_io_handle_t io_handle)
{
    pn532_packetbuffer[0] = PN532_COMMAND_INLISTPASSIVETARGET;
    pn532_packetbuffer[1] = 1;
    pn532_packetbuffer[2] = 0;

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "About to inList passive target");
#endif

    esp_err_t err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 3, PN532_WRITE_TIMEOUT);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "Could not send inlistPassiveTarget message");
#endif
        return err;
    }

    err = pn532_wait_ready(io_handle, 10000);
    if (ESP_OK != err)
        return err;

    err = pn532_read_data(io_handle, pn532_packetbuffer, sizeof(pn532_packetbuffer), PN532_READ_TIMEOUT);
    if (ESP_OK != err)
        return err;

    if (pn532_packetbuffer[0] == 0 && pn532_packetbuffer[1] == 0 && pn532_packetbuffer[2] == 0xff)
    {
        uint8_t length = pn532_packetbuffer[3];
        if (0 != ((pn532_packetbuffer[4] + length) & 0xFF))
        {
#ifdef CONFIG_PN532DEBUG
            ESP_LOGI(TAG, "Length check invalid 0x%.2X 0x%.2X", length, pn532_packetbuffer[4]);
#endif
            return ESP_FAIL;
        }
        if (pn532_packetbuffer[5] == PN532_PN532TOHOST && pn532_packetbuffer[6] == PN532_RESPONSE_INLISTPASSIVETARGET)
        {
            if (pn532_packetbuffer[7] != 1)
            {
#ifdef CONFIG_PN532DEBUG
                ESP_LOGI(TAG, "Unhandled number of targets inlisted");
#endif
                ESP_LOGI(TAG, "Number of tags inListed: %d", pn532_packetbuffer[7]);
                return ESP_FAIL;
            }

            pn532_inListedTag = pn532_packetbuffer[8];
            ESP_LOGI(TAG, "inList tag %d", pn532_inListedTag);

            return ESP_OK;
        }
        else
        {
#ifdef CONFIG_PN532DEBUG
            ESP_LOGI(TAG, "Unexpected response to inlist passive host");
#endif
            return ESP_FAIL;
        }
    }

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "Preamble missing");
#endif
    return ESP_FAIL;
}

esp_err_t ntag2xx_get_model(pn532_io_handle_t io_handle, NTAG2XX_MODEL *model)
{
    if (io_handle == NULL || model == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    *model = NTAG2XX_UNKNOWN;

    uint8_t page_mem[16];
    esp_err_t err = ntag2xx_read_page(io_handle, 0, page_mem, sizeof(page_mem));
    if (err != ESP_OK)
        return err;

    int raw_capacity = page_mem[14] * 8;
    ESP_LOGI(TAG, "raw capacity: %d bytes", raw_capacity);

    switch (page_mem[14])
    {
    case 0x12:
        *model = NTAG2XX_NTAG213;
        break;

    case 0x3e:
        *model = NTAG2XX_NTAG215;
        break;

    case 0x6d:
        *model = NTAG2XX_NTAG216;
        break;

    default:
        *model = NTAG2XX_UNKNOWN;
    }

    return ESP_OK;
}

esp_err_t ntag2xx_authenticate(pn532_io_handle_t io_handle, uint8_t page, uint8_t *key, uint8_t *uid, uint8_t uid_length)
{
    pn532_packetbuffer[0] = PN532_COMMAND_INDATAEXCHANGE;
    pn532_packetbuffer[1] = 1;
    pn532_packetbuffer[2] = MIFARE_CMD_AUTH_A;
    pn532_packetbuffer[3] = page;

    memcpy(&pn532_packetbuffer[4], key, 6);
    if (uid_length > 10)
    {
        uid_length = 10;
    }
    memcpy(&pn532_packetbuffer[10], uid, uid_length);

    esp_err_t err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 10 + uid_length, PN532_WRITE_TIMEOUT);

    return err;
}

esp_err_t ntag2xx_read_page(pn532_io_handle_t io_handle, uint8_t page, uint8_t *buffer, size_t read_len)
{
    // TAG Type       PAGES   USER START    USER STOP
    // --------       -----   ----------    ---------
    // NTAG 203       42      4             39
    // NTAG 213       45      4             39
    // NTAG 215       135     4             129
    // NTAG 216       231     4             225

    if (page >= 231 || read_len == 0)
    {
#ifdef CONFIG_MIFAREDEBUG
        ESP_LOGI(TAG, "Page value out of range");
#endif
        return ESP_ERR_INVALID_ARG;
    }

    if (read_len > 16)
        read_len = 16;

#ifdef CONFIG_MIFAREDEBUG
    ESP_LOGI(TAG, "Reading page %d", page);
#endif

    /* Prepare the command */
    pn532_packetbuffer[0] = PN532_COMMAND_INDATAEXCHANGE;
    pn532_packetbuffer[1] = 1;               /* Card number */
    pn532_packetbuffer[2] = MIFARE_CMD_READ; /* Mifare Read command = 0x30 */
    pn532_packetbuffer[3] = page;            /* Page Number (0..63 in most cases) */

    /* Send the command */
    esp_err_t err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 4, PN532_WRITE_TIMEOUT);
    if (err != ESP_OK)
    {
#ifdef CONFIG_MIFAREDEBUG
        ESP_LOGI(TAG, "write failed or ACK not received for command");
#endif
        return err;
    }

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "ntag2xx_ReadPage(): Waiting for IRQ/ready");
#endif
    err = pn532_wait_ready(io_handle, 100);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "ntag2xx_ReadPage(): Timeout occurred");
#endif
        return err;
    }

    /* Read the response packet */
    err = pn532_read_data(io_handle, pn532_packetbuffer, 26, PN532_READ_TIMEOUT);
    if (err != ESP_OK)
        return err;

#ifdef CONFIG_MIFAREDEBUG
    ESP_LOGI(TAG, "Received: ");
    ESP_LOG_BUFFER_HEX_LEVEL(TAG, pn532_packetbuffer, 26, ESP_LOG_DEBUG);
#endif

    uint8_t status = pn532_packetbuffer[7];
    // check error code of status byte
    if ((status & 0x3F) == 0x00)
    {
        memcpy(buffer, pn532_packetbuffer + 8, read_len);
    }
    else
    {
#ifdef CONFIG_MIFAREDEBUG
        ESP_LOGI(TAG, "Status byte indicates an error: 0x%02x", pn532_packetbuffer[7]);
#endif
        return ESP_FAIL;
    }

    /* Display data for debug if requested */
#ifdef CONFIG_MIFAREDEBUG
    ESP_LOGI(TAG, "Page %d", page);
    ESP_LOG_BUFFER_HEX_LEVEL(TAG, buffer, 4, ESP_LOG_DEBUG);
#endif

    // Return OK signal
    return ESP_OK;
}

esp_err_t ntag2xx_write_page(pn532_io_handle_t io_handle, uint8_t page, const uint8_t *data)
{
    // TAG Type       PAGES   USER START    USER STOP
    // --------       -----   ----------    ---------
    // NTAG 203       42      4             39
    // NTAG 213       45      4             39
    // NTAG 215       135     4             129
    // NTAG 216       231     4             225

    if ((page < 4) || (page > 225))
    {
#ifdef CONFIG_MIFAREDEBUG
        ESP_LOGI(TAG, "Page value out of range");
#endif
        // Return Failed Signal
        return 0;
    }

#ifdef CONFIG_MIFAREDEBUG
    ESP_LOGI(TAG, "Trying to write 4 byte page %d", page);
#endif

    /* Prepare the first command */
    pn532_packetbuffer[0] = PN532_COMMAND_INDATAEXCHANGE;
    pn532_packetbuffer[1] = 1;                           /* Card number */
    pn532_packetbuffer[2] = MIFARE_ULTRALIGHT_CMD_WRITE; /* Mifare Ultralight Write command = 0xA2 */
    pn532_packetbuffer[3] = page;                        /* Page Number (0..63 for most cases) */
    memcpy(pn532_packetbuffer + 4, data, 4);             /* Data Payload */

    /* Send the command */
    esp_err_t err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 8, PN532_WRITE_TIMEOUT);
    if (err != ESP_OK)
    {
#ifdef CONFIG_MIFAREDEBUG
        ESP_LOGI(TAG, "Failed to receive ACK for write command");
#endif
        return err;
    }

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "ntag2xx_WritePage(): Waiting for IRQ/ready");
#endif
    err = pn532_wait_ready(io_handle, 100);
    if (ESP_OK != err)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "ntag2xx_WritePage(): Timeout occurred");
#endif
        return err;
    }

    /* Read the response packet */
    err = pn532_read_data(io_handle, pn532_packetbuffer, 26, PN532_READ_TIMEOUT);
    return err;
}

esp_err_t pn532_in_auto_poll(pn532_io_handle_t io_handle,
                             uint8_t poll_nr,
                             uint8_t period,
                             const uint8_t *types,
                             uint8_t type_count,
                             pn532_autopoll_result_t *result,
                             int32_t timeout_ms)
{
    esp_err_t err;

    if (io_handle == NULL || io_handle->driver_data == NULL ||
        types == NULL || type_count == 0 || result == NULL)
    {
        ESP_LOGW(TAG, "--- Debug Invalid Args ---");
        ESP_LOGI(TAG, "io_handle:    %p", (void *)io_handle);

        // Lưu ý: Chỉ in driver_data nếu io_handle khác NULL để tránh sập chip (crash)
        if (io_handle != NULL)
        {
            ESP_LOGI(TAG, "driver_data:  %p", (void *)io_handle->driver_data);
        }
        else
        {
            ESP_LOGW(TAG, "driver_data:  Cannot access (io_handle is NULL)");
        }

        ESP_LOGI(TAG, "types:        %p", (void *)types);
        ESP_LOGI(TAG, "type_count:   %u", (unsigned int)type_count);
        ESP_LOGI(TAG, "result:       %p", (void *)result);
        ESP_LOGW(TAG, "--------------------------");

        return ESP_ERR_INVALID_ARG;
    }

    if (poll_nr == 0)
    { // theo spec: 0 là không hợp lệ ở đây
        return ESP_ERR_INVALID_ARG;
    }

    if (period == 0 || period > 0x0F)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (type_count > 15)
    { // spec: N ≤ 15
        return ESP_ERR_INVALID_ARG;
    }

    // Chuẩn bị command buffer:
    // D4 60 PollNr Period Type1 [Type2] ... [TypeN]
    uint8_t cmd_len = 3 + type_count;
    if (cmd_len > PN532_COMMAND_BUFFER_LEN)
    {
        return ESP_ERR_INVALID_ARG;
    }

    pn532_packetbuffer[0] = PN532_COMMAND_INAUTOPOLL;
    pn532_packetbuffer[1] = poll_nr;
    pn532_packetbuffer[2] = period;
    for (uint8_t i = 0; i < type_count; ++i)
    {
        pn532_packetbuffer[3 + i] = types[i];
    }

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "Sending InAutoPoll: PollNr=0x%02X, Period=0x%02X, type_count=%d",
             poll_nr, period, type_count);
#endif

    // Gửi command + chờ ACK
    err = pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, cmd_len, PN532_WRITE_TIMEOUT);
    if (err != ESP_OK)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "pn532_in_auto_poll(): Failed to send command or no ACK");
#endif
        return err;
    }

    // Chờ PN532 xử lý auto-polling (thời gian do caller quyết định)
#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "pn532_in_auto_poll(): Waiting for IRQ/ready");
#endif
    err = pn532_wait_ready(io_handle, timeout_ms);
    if (err != ESP_OK)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "pn532_in_auto_poll(): Timeout or error while waiting for response");
#endif
        ESP_LOGE(TAG, "Gặp lỗi rồi 2: %s", esp_err_to_name(err));
        return err;
    }

    // Đọc frame phản hồi
    err = pn532_read_data(io_handle, pn532_packetbuffer, sizeof(pn532_packetbuffer), PN532_READ_TIMEOUT);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Gặp lỗi rồi 3: %s", esp_err_to_name(err));
        return err;
    }

    // Frame PN532 kiểu chuẩn:
    // [0]   0x00
    // [1]   0xFF
    // [2]   PREAMBLE hoặc 0xFF tuỳ driver; ở driver này đang check 0,0,0xFF
    if (pn532_packetbuffer[0] != 0x00 ||
        pn532_packetbuffer[1] != 0x00 ||
        pn532_packetbuffer[2] != 0xFF)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "pn532_in_auto_poll(): Preamble missing or invalid");
        ESP_LOG_BUFFER_HEX_LEVEL(TAG, pn532_packetbuffer, 10, ESP_LOG_DEBUG);
#endif
        ESP_LOGE(TAG, "Gặp lỗi rồi 4: %s", esp_err_to_name(err));
        return ESP_FAIL;
    }

    uint8_t len = pn532_packetbuffer[3];
    uint8_t lcs = pn532_packetbuffer[4];

    // Kiểm tra LEN + LCS == 0x00 (mod 256)
    if (((uint8_t)(len + lcs)) != 0x00)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "pn532_in_auto_poll(): Length checksum invalid (LEN=0x%02X, LCS=0x%02X)", len, lcs);
#endif
        ESP_LOGE(TAG, "Gặp lỗi rồi 5: %s", esp_err_to_name(err));
        return ESP_FAIL;
    }

    // [5] = TFI, [6] = Command code (response)
    uint8_t tfi = pn532_packetbuffer[5];
    uint8_t command = pn532_packetbuffer[6];

    if (tfi != PN532_PN532TOHOST || command != PN532_RESPONSE_INAUTOPOLL)
    {
#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "pn532_in_auto_poll(): Unexpected response TFI=0x%02X, CMD=0x%02X", tfi, command);
#endif
        return ESP_FAIL;
    }

    // Payload thực (không tính TFI, CMD) dài: len - 2
    // Byte đầu payload: NbTg
    uint8_t payload_len = len - 2;
    uint8_t idx = 7;           // NbTg nằm ở pn532_packetbuffer[7]
    uint8_t end_idx = 5 + len; // index cuối của PDn (không tính checksum frame)

    if (payload_len == 0 || idx >= end_idx)
    {
        // Không có payload => NbTg = 0
        memset(result, 0, sizeof(*result));
        return ESP_OK;
    }

    uint8_t nbTg = pn532_packetbuffer[idx++];
    result->nb_targets = nbTg;

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "pn532_in_auto_poll(): NbTg = %d", nbTg);
#endif

    if (nbTg == 0)
    {
        // Không tìm thấy thẻ
        return ESP_OK;
    }

    if (nbTg > PN532_AUTOPOLL_MAX_TARGETS)
    {
        // PN532 chỉ trả max 2, nhưng ta vẫn clamp để an toàn
        nbTg = PN532_AUTOPOLL_MAX_TARGETS;
    }

    // Parse lần lượt [Type i] [Ln i] [AutoPollTargetData i[]]
    for (uint8_t t = 0; t < nbTg && idx < end_idx; ++t)
    {
        if (idx + 2 > end_idx)
        {
#ifdef CONFIG_PN532DEBUG
            ESP_LOGI(TAG, "pn532_in_auto_poll(): Not enough data for Type/Ln of target %d", t);
#endif
            return ESP_FAIL;
        }

        uint8_t type_i = pn532_packetbuffer[idx++];
        uint8_t len_i = pn532_packetbuffer[idx++];

        result->targets[t].type = type_i;

        if (idx + len_i > end_idx)
        {
#ifdef CONFIG_PN532DEBUG
            ESP_LOGI(TAG, "pn532_in_auto_poll(): Not enough data for AutoPollTargetData %d (len=%d)", t, len_i);
#endif
            return ESP_FAIL;
        }

        // Giới hạn độ dài copy vào buffer local
        uint8_t copy_len = (len_i > PN532_AUTOPOLL_MAX_DATA_LEN) ? PN532_AUTOPOLL_MAX_DATA_LEN : len_i;
        memcpy(result->targets[t].data, &pn532_packetbuffer[idx], copy_len);
        result->targets[t].len = copy_len;

#ifdef CONFIG_PN532DEBUG
        ESP_LOGI(TAG, "Target %d: Type=0x%02X, Len=%d", t, type_i, len_i);
        ESP_LOG_BUFFER_HEX_LEVEL(TAG, result->targets[t].data, copy_len, ESP_LOG_DEBUG);
#endif

        // Bỏ qua phần còn lại nếu len_i > copy_len
        idx += len_i;
    }

    return ESP_OK;
}

esp_err_t pn532_power_down(pn532_io_handle_t io_handle)
{
    if (io_handle == NULL || io_handle->driver_data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    pn532_packetbuffer[0] = PN532_COMMAND_POWERDOWN;
    pn532_packetbuffer[1] = 0x80;
    pn532_packetbuffer[2] = 0x00;

#ifdef CONFIG_PN532DEBUG
    ESP_LOGI(TAG, "Sending PowerDown command...");
#endif
    return pn532_send_command_wait_ack(io_handle, pn532_packetbuffer, 3, PN532_WRITE_TIMEOUT);
}
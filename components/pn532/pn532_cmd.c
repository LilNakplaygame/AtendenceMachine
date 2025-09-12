#include "esp_log.h"
#include "pn532_packet.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "pn532_cmd.h"

uint8_t from_sam_config_mode(enum SAMConfigMode cfg) {
    switch(cfg) {
        case NormalMode: return 0x01;
        case VirtualCard: return 0x02;
        case WiredCard: return 0x03;
        case DualCard: return 0x04;
    }
    return 0x00;
}

uint8_t from_baudrate_config(enum BaudrateConfig cfg) {
    switch (cfg) {
        case ISO_14443_A_106KBPS: return 0x00;
        case FELICA_212KBPS: return 0x01;
        case FELICA_414KBPS: return 0x02;
        case ISO_14443_3B_106KBPS: return 0x03;
        case JEWEL_106KBPS: return 0x04;
    }
    return 0x00;
}

esp_err_t SAMConfiguration(i2c_master_dev_handle_t pn532_i2c, enum SAMConfigMode mode, uint8_t timeout, bool irq) {
    uint8_t data[4] = {0x14, 0x00, 0x00, 0x00};
    data[1] = from_sam_config_mode(mode);
    data[2] = timeout;
    if (irq) {
        data[3] = 0x01;
    }

    esp_err_t send_result = send_cmd_frame(pn532_i2c, data, 4);
    if (send_result != ESP_OK) {
        return send_result;
    }

    uint8_t received_data = 0;
    esp_err_t receive_result = receive_res_data(pn532_i2c, &received_data, 1);

    if (receive_result != ESP_OK) {
        return receive_result;
    }
    if (received_data != 0x15) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    return ESP_OK;
}

esp_err_t InListPassiveTarget(i2c_master_dev_handle_t pn532_i2c, uint8_t maximum_target, enum BaudrateConfig bcfg) {
    if (bcfg != ISO_14443_A_106KBPS) {
        ESP_LOGW("PN532", "Not Implemented");
        return ESP_OK;
    }

    uint8_t data[3] = {0x4A, 0x00, 0x00};
    if (maximum_target > 2) {
        ESP_LOGE("PN532", "Maximum target must be smaller than 2");
        return ESP_ERR_INVALID_RESPONSE;
    }
    data[1] = maximum_target;
    data[2] = from_baudrate_config(bcfg);

    esp_err_t send_result = send_cmd_frame(pn532_i2c, data, 3);
    if (send_result != ESP_OK) {
        return send_result;
    }

    // Assumming the card serial number is 4-bit
    // 5 = 1 (Tg) + 2 (SENS_RES) + 1 (SEL_RES) + 1 (NFCIDLength)
    // 4 bytes NFCID
    // 1 byte ATSLen
    size_t received_data_len = 2 + (5 + 4 + 1) * maximum_target;
    uint8_t* received_data = malloc(received_data_len);
    esp_err_t receive_result = receive_res_data(pn532_i2c, received_data, received_data_len);

    ESP_LOGI("PN532", "Received %d target", data[1]);
    for (size_t i = 0; i < received_data[1]; i++) {
        size_t uid_start_index = 2 + 5 * (i + 1);
        for (size_t uid_index = 0; uid_index < 4; uid_index++) {
            uint8_t uid_data = received_data[uid_start_index + uid_index];
            ESP_LOGI("PN532", "Card [%d]: UID[%d] = 0x%X", i + 1, uid_index, uid_data);
        }
    }

    free(received_data);
    received_data = NULL;

    // Temporarily ignore its result
    // if (receive_result != ESP_OK) {
    //     return receive_result;
    // }

    return ESP_OK;
}
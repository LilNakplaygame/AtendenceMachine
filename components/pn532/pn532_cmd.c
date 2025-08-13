#include "pn532_packet.h"
#include <stddef.h>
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
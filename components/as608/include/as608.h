#ifndef AS608_H
#define AS608_H

#include <stdint.h>
#include "esp_err.h"

#define AS608_ADDR 0xFFFFFFFF
#define AS608_UART UART_NUM_2
#define AS608_BAUD_SETTTING 115200
#define AS608_DATA_PACKET_SIZE 0
#define AS608_SEC_LEVEL 5
#define ENROLL_ID 1
#define MAX_FINGER 20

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

void as608_init(int sec_level, uint32_t dev_adress, int data_packet_size, int bau_set);
esp_err_t as608_vfypwd(uint32_t pass);
esp_err_t as608_setpwd(uint32_t pass);
esp_err_t as608_control(uint8_t code);
esp_err_t as608_templeteNum(uint16_t *n);
// esp_err_t as608_autosearch(uint8_t time, uint16_t start_bit, uint16_t quantity, uint16_t *page_id, uint16_t *match_score);
esp_err_t as608_gr_identify(uint16_t *page_id, uint16_t *match_score);
esp_err_t as608_get_image(void);
esp_err_t as608_image2Tz(uint8_t buffer_id);
esp_err_t as608_regModel(void);
esp_err_t as608_upimage(void);
esp_err_t as608_downimage(void);
esp_err_t as608_upchar(uint8_t buffer_id);
esp_err_t as608_downchar(uint8_t buffer_id);
esp_err_t as608_store(uint8_t buffer_id, uint16_t page_id);
esp_err_t as608_search(uint8_t buffer_id, uint16_t start_page, uint16_t page_num, uint16_t *finger_id, uint16_t *match_score);
esp_err_t as608_deletchar(uint16_t page_id, uint16_t num);
esp_err_t as608_empty(void);
esp_err_t as608_readindextable(uint8_t page, uint8_t *buffer);
esp_err_t as608_genbinimage(uint8_t type);
esp_err_t ads608_highspeedsearch(uint8_t buffer_id, uint16_t start_page, uint16_t page_num, uint16_t *finger_id, uint16_t *match_score);
esp_err_t as608_match(void);
esp_err_t as608_enroll(uint16_t *finger_id);
uint16_t as608_find_empty_id(void);
#endif
#ifndef AS608_H
#define AS608_H

#include <stdint.h>
#include "esp_err.h"

#define AS608_UART_NUM UART_NUM_2
#define AS608_ADDR 0xFFFFFFFF
#define AS608_BAUD_SETTTING 115200
#define AS608_DATA_PACKET_SIZE 0
#define AS608_SEC_LEVEL 5
#define AS608_ENROLL_ID 1
#define AS608_MAX_FINGER 20
#define AS608_MAX_SEARCH 100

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

typedef struct
{
    uint16_t id;
    uint16_t score;
} finger_data_t;

void as608_init(int sec_level, uint32_t dev_adress, int data_packet_size, int bau_set);
esp_err_t as608_do_enroll(uint16_t *id_out);
esp_err_t as608_do_search(finger_data_t *out);
esp_err_t as608_do_empty(void);

#endif
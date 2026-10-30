/**
 * @file as608_defs.h
 * @brief AS608/R307 Definitions & Hardcoded Configuration
 */

#ifndef AS608_DEFS_H
#define AS608_DEFS_H

#include <stdint.h>
#include "driver/uart.h" // Để dùng UART_NUM_x

#ifdef __cplusplus
extern "C"
{
#endif

/* =========================================================================
 * 1. HARDWARE CONFIGURATION (SỬA TRỰC TIẾP TẠI ĐÂY)
 * ========================================================================= */
#define AS608_UART_PORT UART_NUM_1
#define AS608_PIN_TX 17       // Chân TX của ESP nối RX của AS608
#define AS608_PIN_RX 16       // Chân RX của ESP nối TX của AS608
#define AS608_PIN_IRQ 5       // Chân WAK/Touch
#define AS608_BAUD_RATE 115200 // Tốc độ mục tiêu. Code sẽ tự auto-upgrade AS608 lên tốc độ này!
#define AS608_DEVICE_ADDR 0xFFFFFFFF

/* =========================================================================
 * 2. Protocol Constants
 * ========================================================================= */
#define AS608_HEADER 0xEF01
#define AS608_PID_COMMAND 0x01
#define AS608_PID_DATA 0x02
#define AS608_PID_ACK 0x07
#define AS608_PID_END_DATA 0x08
#define AS608_MAX_PACKET_LEN 64
#define AS608_CHAR_BUFFER_1 0x01
#define AS608_CHAR_BUFFER_2 0x02

/* =========================================================================
 * 3. Instruction Codes
 * ========================================================================= */
#define AS608_CMD_GEN_IMG 0x01
#define AS608_CMD_IMG_2_TZ 0x02
#define AS608_CMD_MATCH 0x03
#define AS608_CMD_SEARCH 0x04
#define AS608_CMD_REG_MODEL 0x05
#define AS608_CMD_STORE 0x06
#define AS608_CMD_LOAD_CHAR 0x07
#define AS608_CMD_UP_CHAR 0x08
#define AS608_CMD_DOWN_CHAR 0x09
#define AS608_CMD_UP_IMAGE 0x0A
#define AS608_CMD_DOWN_IMAGE 0x0B
#define AS608_CMD_DELETE 0x0C
#define AS608_CMD_EMPTY 0x0D
#define AS608_CMD_WRITE_REG 0x0E
#define AS608_CMD_READ_SYS_PARA 0x0F
#define AS608_CMD_ENROLL 0x10
#define AS608_CMD_IDENTIFY 0x11
#define AS608_CMD_SET_PWD 0x12
#define AS608_CMD_VFY_PWD 0x13
#define AS608_CMD_GET_RANDOM 0x14
#define AS608_CMD_SET_ADDR 0x15
#define AS608_CMD_READ_INF_PAGE 0x16
#define AS608_CMD_PORT_CONTROL 0x17
#define AS608_CMD_WRITE_NOTEPAD 0x18
#define AS608_CMD_READ_NOTEPAD 0x19
#define AS608_CMD_BURN_CODE 0x1A
#define AS608_CMD_HI_SPEED_SEARCH 0x1B
#define AS608_CMD_GEN_BIN_IMG 0x1C
#define AS608_CMD_VALID_TEMPLATE 0x1D
#define AS608_CMD_READ_INDEX 0x1F
#define AS608_CMD_SLEEP 0x33

/* =========================================================================
 * 4. Confirmation Codes (Error/Status)
 * ========================================================================= */
#define AS608_OK 0x00
#define AS608_ERR_RX 0x01
#define AS608_ERR_NO_FINGER 0x02
#define AS608_ERR_ENROLL_FAIL 0x03
#define AS608_ERR_BAD_IMG_DISORDER 0x04
#define AS608_ERR_BAD_IMG_WET 0x05
#define AS608_ERR_BAD_IMG_MESSY 0x06
#define AS608_ERR_BAD_IMG_SMALL 0x07
#define AS608_ERR_NOT_MATCH 0x08
#define AS608_ERR_NOT_FOUND 0x09
#define AS608_ERR_MERGE_FAIL 0x0A
#define AS608_ERR_ADDR_OVER 0x0B
#define AS608_ERR_READ_TMPL 0x0C
#define AS608_ERR_UP_TMPL 0x0D
#define AS608_ERR_CANT_RX_DATA 0x0E
#define AS608_ERR_UP_IMG 0x0F
#define AS608_ERR_DELETE_FAIL 0x10
#define AS608_ERR_CLEAR_FAIL 0x11
#define AS608_ERR_WRONG_PWD 0x13
#define AS608_ERR_NO_VALID_IMG 0x15
#define AS608_ERR_FLASH_WRITE 0x18
#define AS608_ERR_NO_DEF 0x19
#define AS608_ERR_INVALID_REG 0x1A
#define AS608_ERR_INCORRECT_CFG 0x1B
#define AS608_ERR_WRONG_NOTEPAD 0x1C
#define AS608_ERR_PORT_FAIL 0x1D
#define AS608_ACK_DATA_OK 0xF0 // Mã xác nhận thành công cho gói có dữ liệu theo sau (Trang 16 Datasheet)

#define AS608_CAPACITY 1000

#ifdef __cplusplus
}
#endif

#endif /* AS608_DEFS_H */
/**
 * @file as608_driver.c
 * @brief Implementation of AS608 Driver (Simplified Config)
 */

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h" // Thêm thư viện GPIO
#include "as608_driver.h"

#define DEBUG_AS608 1

static const char *TAG = "AS608";

// Macro hỗ trợ log gói tin gọn gàng
#if DEBUG_AS608
#define AS608_LOG_PACKET(label, data, len)                    \
    do                                                        \
    {                                                         \
        ESP_LOGI(TAG, "DEBUG %s (%d bytes):", label, len);    \
        ESP_LOG_BUFFER_HEXDUMP(TAG, data, len, ESP_LOG_INFO); \
    } while (0)
#else
#define AS608_LOG_PACKET(label, data, len)
#endif

// Macro CHECK để kiểm tra lỗi nhanh
#define CHECK(call_)             \
    do                           \
    {                            \
        esp_err_t __r = (call_); \
        if (__r != ESP_OK)       \
        {                        \
            return __r;          \
        }                        \
    } while (0)

static as608_config_t s_cfg;
static SemaphoreHandle_t s_irq_sem = NULL;
static SemaphoreHandle_t s_mutex = NULL;
static QueueHandle_t s_uart_queue = NULL;
static bool s_is_initialized = false;

/* Timeouts (ms) */
#define TIMEOUT_CMD_DEFAULT 1000
#define TIMEOUT_CMD_PROCESS 2000
#define WAIT_FINGER_UP_MS 2000
#define ENROLL_WAIT_MS 15000

/* =========================================================================
 * Low-Level Helpers & Protocol
 * ========================================================================= */

static void IRAM_ATTR as608_isr_handler(void *arg)
{
    if (s_irq_sem)
    {
        BaseType_t hp = pdFALSE;
        xSemaphoreGiveFromISR(s_irq_sem, &hp);
        portYIELD_FROM_ISR(hp);
    }
}

static uint16_t calc_checksum(const uint8_t *packet, int start, int end)
{
    uint16_t sum = 0;
    for (int i = start; i < end; i++)
        sum += packet[i];
    return sum;
}

static void log_error_code(uint8_t code)
{
    switch (code)
    {
    case AS608_OK:
        break;
    case AS608_ERR_RX:
        ESP_LOGE(TAG, "RX Error");
        break;
    case AS608_ERR_NO_FINGER:
        ESP_LOGW(TAG, "No finger");
        break;
    case AS608_ERR_NOT_MATCH:
        ESP_LOGW(TAG, "Not matched");
        break;
    case AS608_ERR_NOT_FOUND:
        ESP_LOGW(TAG, "Not found in lib");
        break;
    case AS608_ERR_BAD_IMG_SMALL:
        ESP_LOGE(TAG, "Image too small/bad");
        break;
    case AS608_ERR_MERGE_FAIL:
        ESP_LOGE(TAG, "Merge failed");
        break;
    default:
        ESP_LOGE(TAG, "AS608 Error: 0x%02X", code);
        break;
    }
}

static esp_err_t send_packet(uint8_t cmd, const uint8_t *data, uint16_t len)
{
    uint8_t pkt[AS608_MAX_PACKET_LEN];
    int idx = 0;

    // Header 0xEF01
    pkt[idx++] = (uint8_t)(AS608_HEADER >> 8);
    pkt[idx++] = (uint8_t)(AS608_HEADER & 0xFF);

    // Address (Hardcoded from DEFS)
    pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR >> 24);
    pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR >> 16);
    pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR >> 8);
    pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR & 0xFF);

    pkt[idx++] = AS608_PID_COMMAND;

    uint16_t pkt_len = len + 3;
    pkt[idx++] = (uint8_t)(pkt_len >> 8);
    pkt[idx++] = (uint8_t)(pkt_len & 0xFF);

    pkt[idx++] = cmd;

    if (len > 0 && data)
    {
        memcpy(&pkt[idx], data, len);
        idx += len;
    }

    uint16_t sum = calc_checksum(pkt, 6, idx);
    pkt[idx++] = (uint8_t)(sum >> 8);
    pkt[idx++] = (uint8_t)(sum & 0xFF);

    AS608_LOG_PACKET("TX", pkt, idx);

    int written = uart_write_bytes(s_cfg.uart_port, (const char *)pkt, idx);
    return (written == idx) ? ESP_OK : ESP_FAIL;
}

static esp_err_t receive_ack(uint8_t *rx_buf, size_t buf_len, uint32_t timeout_ms, uint8_t *out_code)
{
    size_t received = 0;
    uint64_t start = esp_timer_get_time() / 1000;

    while (received < 9)
    {
        if ((esp_timer_get_time() / 1000) - start > timeout_ms)
            return ESP_ERR_TIMEOUT;

        int len = uart_read_bytes(s_cfg.uart_port, &rx_buf[received], 9 - received, pdMS_TO_TICKS(10));
        if (len > 0)
            received += len;
    }

    if (rx_buf[0] != 0xEF || rx_buf[1] != 0x01)
        return ESP_FAIL;

    uint16_t pkt_len = ((uint16_t)rx_buf[7] << 8) | rx_buf[8];
    size_t total_need = 9 + pkt_len;

    if (total_need > buf_len)
        return ESP_ERR_INVALID_SIZE;

    while (received < total_need)
    {
        if ((esp_timer_get_time() / 1000) - start > timeout_ms)
            return ESP_ERR_TIMEOUT;

        int len = uart_read_bytes(s_cfg.uart_port, &rx_buf[received], total_need - received, pdMS_TO_TICKS(10));
        if (len > 0)
            received += len;
    }

    AS608_LOG_PACKET("RX", rx_buf, received);

    if (out_code)
        *out_code = rx_buf[9];

    log_error_code(rx_buf[9]);

    return (rx_buf[9] == AS608_OK) ? ESP_OK : ESP_FAIL;
}

static esp_err_t cmd_get_image(void)
{
    CHECK(send_packet(AS608_CMD_GEN_IMG, NULL, 0));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, NULL);
}

static esp_err_t cmd_img_to_tz(uint8_t buffer_id)
{
    CHECK(send_packet(AS608_CMD_IMG_2_TZ, &buffer_id, 1));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

static esp_err_t cmd_reg_model(void)
{
    CHECK(send_packet(AS608_CMD_REG_MODEL, NULL, 0));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

static esp_err_t cmd_store(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t data[3];
    data[0] = buffer_id;
    data[1] = (uint8_t)(page_id >> 8);
    data[2] = (uint8_t)(page_id & 0xFF);
    CHECK(send_packet(AS608_CMD_STORE, data, 3));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

static esp_err_t cmd_search(uint8_t buffer_id, uint16_t start, uint16_t count, uint16_t *id, uint16_t *score)
{
    uint8_t data[5];
    data[0] = buffer_id;
    data[1] = (uint8_t)(start >> 8);
    data[2] = (uint8_t)(start & 0xFF);
    data[3] = (uint8_t)(count >> 8);
    data[4] = (uint8_t)(count & 0xFF);

    CHECK(send_packet(AS608_CMD_SEARCH, data, 5));

    uint8_t buf[20];
    uint8_t code;
    esp_err_t ret = receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, &code);

    if (ret == ESP_OK)
    {
        if (id)
            *id = ((uint16_t)buf[10] << 8) | buf[11];
        if (score)
            *score = ((uint16_t)buf[12] << 8) | buf[13];
    }
    else if (code == AS608_ERR_NOT_FOUND)
    {
        return ESP_ERR_NOT_FOUND;
    }
    return ret;
}

static esp_err_t cmd_delete(uint16_t page_id, uint16_t count)
{
    uint8_t data[4];
    data[0] = (uint8_t)(page_id >> 8);
    data[1] = (uint8_t)(page_id & 0xFF);
    data[2] = (uint8_t)(count >> 8);
    data[3] = (uint8_t)(count & 0xFF);
    CHECK(send_packet(AS608_CMD_DELETE, data, 4));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, NULL);
}

static esp_err_t cmd_read_index_table(uint8_t page, uint8_t *out_table)
{
    CHECK(send_packet(AS608_CMD_READ_INDEX, &page, 1));
    uint8_t buf[48];
    CHECK(receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, NULL));
    memcpy(out_table, &buf[10], 32);
    return ESP_OK;
}

/* =========================================================================
 * Public API
 * ========================================================================= */

esp_err_t as608_init(as608_config_t *config)
{
    if (config == NULL)
        return ESP_ERR_INVALID_ARG;
    if (s_is_initialized)
        return ESP_OK; // Already init

    // [CLEAN CODE] Sao chép cấu hình vào biến tĩnh để dùng toàn cục
    s_cfg = *config;

    // 1. Setup Resources
    if (!s_mutex)
        s_mutex = xSemaphoreCreateMutex();
    if (!s_irq_sem)
        s_irq_sem = xSemaphoreCreateBinary();

    // 2. Setup GPIO IRQ (Dùng pin từ config)
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << s_cfg.irq_pin), // <--- CONFIG
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE};
    CHECK(gpio_config(&io_conf));

    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
    {
        return err;
    }
    CHECK(gpio_isr_handler_add(s_cfg.irq_pin, as608_isr_handler, NULL)); // <--- CONFIG

    // 3. Setup UART (Dùng thông số từ config)
    uart_config_t uart_conf = {
        .baud_rate = s_cfg.baud_rate, // <--- CONFIG
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_APB,
    };
    CHECK(uart_param_config(s_cfg.uart_port, &uart_conf));                                                    // <--- CONFIG
    CHECK(uart_set_pin(s_cfg.uart_port, s_cfg.tx_pin, s_cfg.rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE)); // <--- CONFIG
    CHECK(uart_driver_install(s_cfg.uart_port, 256, 256, 10, &s_uart_queue, 0));                              // <--- CONFIG

    // Clear initial garbage
    xSemaphoreTake(s_irq_sem, 0);
    uart_flush(s_cfg.uart_port);

    s_is_initialized = true;
    ESP_LOGI(TAG, "Initialized on UART%d, TX:%d RX:%d IRQ:%d",
             s_cfg.uart_port, s_cfg.tx_pin, s_cfg.rx_pin, s_cfg.irq_pin);

    return ESP_OK;
}

void as608_deinit(void)
{
    if (s_is_initialized)
    {
        uart_driver_delete(s_cfg.uart_port);
        gpio_isr_handler_remove(s_cfg.irq_pin);
        if (s_mutex)
            vSemaphoreDelete(s_mutex);
        if (s_irq_sem)
            vSemaphoreDelete(s_irq_sem);
        s_is_initialized = false;
        s_mutex = NULL;
        s_irq_sem = NULL;
    }
}

esp_err_t as608_get_next_free_id(uint16_t *id)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    uint8_t table[32];
    esp_err_t ret = cmd_read_index_table(0, table);
    xSemaphoreGive(s_mutex);

    if (ret != ESP_OK)
        return ret;

    for (int i = 0; i < 32; i++)
    {
        for (int bit = 0; bit < 8; bit++)
        {
            if (!((table[i] >> bit) & 0x01))
            {
                *id = (i * 8) + bit;
                return ESP_OK;
            }
        }
    }
    return ESP_FAIL;
}

// Sửa tham số đầu tiên: Nhận ID từ bên ngoài vào (Input)
esp_err_t as608_enroll_finger(uint16_t target_id, uint32_t timeout_ms)
{
    if (!s_is_initialized)
        return ESP_ERR_INVALID_STATE;

    esp_err_t ret;
    TickType_t tick_timeout = (timeout_ms == portMAX_DELAY) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);

    if (xSemaphoreTake(s_mutex, tick_timeout) != pdTRUE)
    {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Enrolling to TARGET ID: %d", target_id); // Log ID sẽ lưu
    ESP_LOGI(TAG, "Waiting for finger (1/2)...");
    if (xSemaphoreTake(s_irq_sem, tick_timeout) != pdTRUE)
    {
        ESP_LOGE(TAG, "BUG");
        xSemaphoreGive(s_mutex);
        return ESP_ERR_TIMEOUT;
    }

    // Step 2: Capture 1st Image
    ret = cmd_get_image();
    if (ret != ESP_OK)
        goto err_exit;

    // Step 3: Convert to Character Buffer 1
    ret = cmd_img_to_tz(AS608_CHAR_BUFFER_1);
    if (ret != ESP_OK)
        goto err_exit;

    ESP_LOGI(TAG, "Image 1 captured. Remove finger.");
    ESP_LOGI(TAG, "Place finger again (2/2)...");

    ret = cmd_get_image();
    if (ret != ESP_OK)
        goto err_exit;

    // Step 7: Convert to Character Buffer 2
    ret = cmd_img_to_tz(AS608_CHAR_BUFFER_2);
    if (ret != ESP_OK)
        goto err_exit;

    // Step 8: Generate Model (Merge)
    ret = cmd_reg_model();
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Fingerprints do not match");
        goto err_exit;
    }

    // Step 9: Store (Lưu vào target_id được truyền vào)
    ret = cmd_store(AS608_CHAR_BUFFER_1, target_id);
    if (ret == ESP_OK)
    {
        ESP_LOGI(TAG, "Enrollment Success! Saved to ID: %d", target_id);
    }

err_exit:
    xSemaphoreGive(s_mutex);
    return ret;
}

esp_err_t as608_search_finger(as608_finger_data_t *result, uint32_t timeout_ms)
{
    if (!s_is_initialized)
        return ESP_ERR_INVALID_STATE;

    TickType_t tick_timeout = (timeout_ms == portMAX_DELAY) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    if (xSemaphoreTake(s_irq_sem, tick_timeout) != pdTRUE)
    {
        return ESP_ERR_TIMEOUT;
    }

    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(1000)) != pdTRUE)
    {
        return ESP_FAIL;
    }

    esp_err_t ret = cmd_get_image();
    if (ret != ESP_OK)
    {
        xSemaphoreGive(s_mutex);
        return ret;
    }

    ret = cmd_img_to_tz(AS608_CHAR_BUFFER_1);
    if (ret != ESP_OK)
    {
        xSemaphoreGive(s_mutex);
        return ret;
    }

    // Search whole library
    uint16_t count;
    as608_get_template_count(&count);

    ret = cmd_search(AS608_CHAR_BUFFER_1, 0, 1000, &result->id, &result->score);

    xSemaphoreGive(s_mutex);
    return ret;
}

esp_err_t as608_delete_id(uint16_t finger_id)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    esp_err_t ret = cmd_delete(finger_id, 1);
    xSemaphoreGive(s_mutex);
    return ret;
}

esp_err_t as608_delete_all(void)
{
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    CHECK(send_packet(AS608_CMD_EMPTY, NULL, 0));
    uint8_t buf[16];
    esp_err_t ret = receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
    xSemaphoreGive(s_mutex);
    return ret;
}

esp_err_t as608_get_template_count(uint16_t *count)
{
    if (count)
        *count = 0;
    return ESP_OK;
}
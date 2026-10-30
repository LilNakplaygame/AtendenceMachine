/**
 * @file as608_driver.c
 * @brief Implementation of AS608 Driver (Simplified Config)
 */

#include "as608_driver.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h" // Thêm thư viện GPIO
#include "esp_sleep.h"
#include "esp_pm.h"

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
static QueueHandle_t s_uart_queue = NULL;
static bool s_is_initialized = false;
static esp_pm_lock_handle_t s_pm_lock = NULL;

/* Timeouts (ms) */
#define TIMEOUT_CMD_DEFAULT 1000
#define TIMEOUT_CMD_PROCESS 2000
#define WAIT_FINGER_UP_MS 2000
#define ENROLL_WAIT_MS 15000

static void IRAM_ATTR as608_isr_handler(void *arg)
{
    // KHÔNG GỌI gpio_intr_disable() ở đây vì hàm này nằm trên Flash.
    // Gọi trong ISR dễ gây Crash (Panic) nếu Flash Cache đang bị tắt.
    // Dùng GPIO_INTR_POSEDGE kết hợp debounce bằng software là đủ an toàn.
    if (s_irq_sem)
    {
        BaseType_t hp = pdFALSE;
        xSemaphoreGiveFromISR(s_irq_sem, &hp);
        if (hp == pdTRUE) {
            portYIELD_FROM_ISR();
        }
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
    case AS608_ACK_DATA_OK:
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
    if (s_pm_lock)
    {
        esp_pm_lock_acquire(s_pm_lock);
    }
    uart_flush_input(s_cfg.uart_port);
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
    if (written != idx)
    {
        if (s_pm_lock)
            esp_pm_lock_release(s_pm_lock);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t receive_ack(uint8_t *rx_buf, size_t buf_len, uint32_t timeout_ms, uint8_t *out_code)
{
    size_t received = 0;
    uint64_t start = esp_timer_get_time() / 1000;
    esp_err_t ret_status = ESP_FAIL; // Khai báo biến lưu kết quả

    while (received < 9)
    {
        if ((esp_timer_get_time() / 1000) - start > timeout_ms)
        {
            ret_status = ESP_ERR_TIMEOUT;
            goto cleanup; // Nhảy xuống cuối để nhả khóa
        }

        int len = uart_read_bytes(s_cfg.uart_port, &rx_buf[received], 9 - received, pdMS_TO_TICKS(10));
        if (len > 0)
            received += len;
    }

    if (rx_buf[0] != 0xEF || rx_buf[1] != 0x01)
    {
        ret_status = ESP_FAIL;
        goto cleanup;
    }

    uint16_t pkt_len = ((uint16_t)rx_buf[7] << 8) | rx_buf[8];
    size_t total_need = 9 + pkt_len;

    if (total_need > buf_len)
    {
        ret_status = ESP_ERR_INVALID_SIZE;
        goto cleanup;
    }

    while (received < total_need)
    {
        if ((esp_timer_get_time() / 1000) - start > timeout_ms)
        {
            ret_status = ESP_ERR_TIMEOUT;
            goto cleanup;
        }

        int len = uart_read_bytes(s_cfg.uart_port, &rx_buf[received], total_need - received, pdMS_TO_TICKS(10));
        if (len > 0)
            received += len;
    }

    AS608_LOG_PACKET("RX", rx_buf, received);

    if (out_code)
        *out_code = rx_buf[9];
    log_error_code(rx_buf[9]);

    ret_status = (rx_buf[9] == AS608_OK || rx_buf[9] == AS608_ACK_DATA_OK) ? ESP_OK : ESP_FAIL;

cleanup:
    if (s_pm_lock)
    {
        esp_pm_lock_release(s_pm_lock);
    }
    return ret_status;
}

esp_err_t cmd_get_image(void)
{
    CHECK(send_packet(AS608_CMD_GEN_IMG, NULL, 0));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, NULL);
}

esp_err_t cmd_img_to_tz(uint8_t buffer_id)
{
    CHECK(send_packet(AS608_CMD_IMG_2_TZ, &buffer_id, 1));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

esp_err_t cmd_reg_model(void)
{
    CHECK(send_packet(AS608_CMD_REG_MODEL, NULL, 0));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

esp_err_t cmd_match(uint16_t *score)
{
    CHECK(send_packet(AS608_CMD_MATCH, NULL, 0));
    uint8_t buf[16];
    uint8_t code;
    esp_err_t ret = receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, &code);
    if (ret == ESP_OK)
    {
        if (score)
            *score = ((uint16_t)buf[10] << 8) | buf[11];
    }
    else if (code == AS608_ERR_NOT_MATCH)
    {
        if (score)
            *score = 0;
        return ESP_ERR_NOT_FOUND;
    }
    return ret;
}

esp_err_t cmd_store(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t data[3];
    data[0] = buffer_id;
    data[1] = (uint8_t)(page_id >> 8);
    data[2] = (uint8_t)(page_id & 0xFF);
    CHECK(send_packet(AS608_CMD_STORE, data, 3));
    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

esp_err_t cmd_search(uint8_t buffer_id, uint16_t start, uint16_t count, uint16_t *id, uint16_t *score)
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

esp_err_t cmd_delete(uint16_t page_id, uint16_t count)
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

esp_err_t cmd_read_index_table(uint8_t page, uint8_t *out_table)
{
    CHECK(send_packet(AS608_CMD_READ_INDEX, &page, 1));
    uint8_t buf[48];
    CHECK(receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, NULL));
    memcpy(out_table, &buf[10], 32);
    return ESP_OK;
}

esp_err_t cmd_empty(void)
{
    CHECK(send_packet(AS608_CMD_EMPTY, NULL, 0));

    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

esp_err_t cmd_set_baudrate(uint8_t multiplier)
{
    uint8_t data[2];
    data[0] = 0x04; // Register 4 is for Baud Rate
    data[1] = multiplier;

    CHECK(send_packet(AS608_CMD_WRITE_REG, data, 2));

    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

esp_err_t as608_driver_init(as608_config_t *config)
{
    if (config == NULL)
        return ESP_ERR_INVALID_ARG;
    if (s_is_initialized)
        return ESP_OK; // Already init

    s_cfg = *config;
    if (!s_irq_sem)
        s_irq_sem = xSemaphoreCreateBinary();

    // 2. Setup GPIO IRQ (Dùng pin từ config)
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << s_cfg.irq_pin),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE};
    CHECK(gpio_config(&io_conf));
    // CHECK(gpio_wakeup_enable(s_cfg.irq_pin, GPIO_INTR_HIGH_LEVEL));
    // CHECK(esp_sleep_enable_gpio_wakeup());
    esp_log_level_set("gpio", ESP_LOG_NONE);
    esp_err_t err = gpio_install_isr_service(0);
    esp_log_level_set("gpio", ESP_LOG_INFO);
    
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
    CHECK(uart_driver_install(s_cfg.uart_port, 1024, 1024, 10, &s_uart_queue, 0));                             // <--- CONFIG (Nang RX 1024, TX 1024 bytes tranh tran template)

    // Clear initial garbage
    xSemaphoreTake(s_irq_sem, 0);
    uart_flush(s_cfg.uart_port);

    s_is_initialized = true;
    esp_pm_lock_create(ESP_PM_APB_FREQ_MAX, 0, "as608_lock", &s_pm_lock);

    // ==========================================
    // AUTO-BAUDRATE DETECTION & UPGRADE
    // ==========================================
    uint8_t dummy_table[32];
    ESP_LOGI(TAG, "Kiem tra module AS608 o baudrate %d...", s_cfg.baud_rate);
    
    // Thử giao tiếp với baudrate mục tiêu (ví dụ 115200)
    err = cmd_read_index_table(0, dummy_table);
    
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Giao tiep AS608 OK o baudrate %d", s_cfg.baud_rate);
    } 
    else 
    {
        ESP_LOGW(TAG, "Khong the ket noi o baudrate %d, thu fallback ve 57600...", s_cfg.baud_rate);
        uart_set_baudrate(s_cfg.uart_port, 57600);
        vTaskDelay(pdMS_TO_TICKS(50));
        
        err = cmd_read_index_table(0, dummy_table);
        if (err == ESP_OK) {
            ESP_LOGW(TAG, "AS608 dang o toc do cu (57600). Bat dau gui lenh upgrade...");
            
            // Tính số nhân N: ví dụ 115200 / 9600 = 12
            uint8_t multiplier = s_cfg.baud_rate / 9600; 
            if (cmd_set_baudrate(multiplier) == ESP_OK) {
                ESP_LOGI(TAG, "AS608 da luu baudrate moi (%d). Doi ESP32 theo...", s_cfg.baud_rate);
            } else {
                ESP_LOGE(TAG, "Loi khi gui lenh set baudrate! Giu nguyen 57600.");
                s_cfg.baud_rate = 57600; // Không đổi được thì chấp nhận chạy 57600
            }
            
            // Đổi lại ESP32 về baudrate mục tiêu
            uart_set_baudrate(s_cfg.uart_port, s_cfg.baud_rate);
            vTaskDelay(pdMS_TO_TICKS(50));
            
            // Xác nhận lại lần cuối
            if (cmd_read_index_table(0, dummy_table) == ESP_OK) {
                ESP_LOGI(TAG, "Auto-Baudrate thanh cong! Dang chay o %d", s_cfg.baud_rate);
            } else {
                ESP_LOGE(TAG, "Mat ket noi hoan toan voi AS608 sau khi doi baudrate!");
                return ESP_FAIL;
            }
        } else {
            ESP_LOGE(TAG, "Khong tim thay AS608 o ca 115200 va 57600! Kiem tra lai day cable.");
            return ESP_FAIL;
        }
    }

    ESP_LOGI(TAG, "Initialized on UART%d, TX:%d RX:%d IRQ:%d",
             s_cfg.uart_port, s_cfg.tx_pin, s_cfg.rx_pin, s_cfg.irq_pin);

    // Tự động truy vấn và in thông tin phần cứng / firmware AS608
    cmd_read_inf_page(NULL);

    return ESP_OK;
}

void as608_driver_deinit(void)
{
    if (s_is_initialized)
    {
        uart_driver_delete(s_cfg.uart_port);
        gpio_isr_handler_remove(s_cfg.irq_pin);
        if (s_irq_sem)
            vSemaphoreDelete(s_irq_sem);
        s_is_initialized = false;
        s_irq_sem = NULL;
    }
}

esp_err_t as608_wait_for_touch(uint32_t timeout_ms)
{
    if (!s_is_initialized)
        return ESP_ERR_INVALID_STATE;

    TickType_t tick_timeout = (timeout_ms == portMAX_DELAY) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);

    while (1)
    {
        // Chờ tín hiệu từ hàm ngắt ISR
        if (xSemaphoreTake(s_irq_sem, tick_timeout) == pdTRUE)
        {
            // NGAY LẬP TỨC: Tắt bão ngắt Level nếu máy vừa tỉnh từ Light Sleep
            gpio_set_intr_type(s_cfg.irq_pin, GPIO_INTR_POSEDGE);

            // DEBOUNCE (LỌC NHIỄU):
            // Ngay khi vừa nhận tín hiệu ngắt, chờ 20ms để tín hiệu ổn định
            vTaskDelay(pdMS_TO_TICKS(20));

            // Xóa các tín hiệu ngắt (bounces) dư thừa tích tụ trong lúc đợi 20ms
            xSemaphoreTake(s_irq_sem, 0);

            // Sau 20ms, đọc lại trạng thái chân IRQ.
            // Nếu nó thực sự CÓ NGƯỜI ĐANG GIỮ TAY (Mức 1 - CAO) thì mới tính là hợp lệ.
            if (gpio_get_level(s_cfg.irq_pin) == 1)
            {
                return ESP_OK; // Xác nhận có người chạm
            }
            else
            {
                // Nếu sau 20ms mà nó rớt về 0 -> ĐÂY LÀ XUNG NHIỄU (Spike).
                // Bỏ qua và quay lại vòng while để chờ lần chạm thật sự tiếp theo.
                ESP_LOGD(TAG, "Bo qua xung nhiễu IRQ");
                // (Đoạn trừ time này bạn có thể làm kỹ hơn nếu cần strict timeout, còn nôm na là bỏ qua nhiễu)
            }
        }
        else
        {
            return ESP_ERR_TIMEOUT; // Hết giờ chờ
        }
    }
}

void as608_resume_irq(void)
{
    if (!s_is_initialized)
        return;
    
    // Đợi người dùng nhấc ngón tay ra khỏi cảm biến (Timeout 1500ms bảo vệ theo Zero-Hang Policy)
    int wait_cycles = 0;
    while (gpio_get_level(s_cfg.irq_pin) == 1 && wait_cycles < 30)
    {
        vTaskDelay(pdMS_TO_TICKS(50));
        wait_cycles++;
    }

    // Xóa tất cả các tín hiệu ngắt rác tích tụ trong quá trình giữ ngón tay
    xSemaphoreTake(s_irq_sem, 0);
}

esp_err_t cmd_sleep(void)
{
    CHECK(send_packet(AS608_CMD_SLEEP, NULL, 0));
    uint8_t buf[16];
    // AS608 sẽ trả lời OK (0x00) rồi mới đi ngủ
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, NULL);
}

esp_err_t cmd_wake_up(void)
{
    // CÁCH ĐÁNH THỨC AS608: Gửi 1 byte rác (0x00) qua UART.
    // Chip AS608 nhận được tín hiệu ở chân RX sẽ tự động tỉnh dậy.
    uint8_t dummy = 0x00;
    uart_write_bytes(s_cfg.uart_port, (const char *)&dummy, 1);

    // Đợi 50ms cho chip khởi động xong bộ xử lý nội bộ
    vTaskDelay(pdMS_TO_TICKS(50));

    // Dọn dẹp lại bộ đệm UART cho sạch sẽ
    uart_flush_input(s_cfg.uart_port);
    return ESP_OK;
}

static esp_err_t uart_read_exact(uint8_t *dst, size_t count, uint32_t timeout_ms)
{
    size_t read_bytes = 0;
    uint64_t start = esp_timer_get_time() / 1000;
    while (read_bytes < count)
    {
        if ((esp_timer_get_time() / 1000) - start > timeout_ms)
        {
            return ESP_ERR_TIMEOUT;
        }
        int len = uart_read_bytes(s_cfg.uart_port, dst + read_bytes, count - read_bytes, pdMS_TO_TICKS(10));
        if (len > 0)
        {
            read_bytes += len;
        }
    }
    return ESP_OK;
}

esp_err_t cmd_up_char(uint8_t buffer_id, uint8_t *out_data, uint16_t *out_len)
{
    if (out_data == NULL || out_len == NULL)
        return ESP_ERR_INVALID_ARG;

    // Gửi lệnh yêu cầu module xuất dữ liệu từ Buffer_ID ra UART
    CHECK(send_packet(AS608_CMD_UP_CHAR, &buffer_id, 1));

    uint8_t buf[16];
    uint8_t code;
    // Nhận gói tin phản hồi (ACK) đầu tiên
    CHECK(receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, &code));
    if (code != AS608_OK)
        return ESP_FAIL;

    if (s_pm_lock)
        esp_pm_lock_acquire(s_pm_lock);

    // Sau gói ACK, AS608 sẽ gửi các gói tin Dữ liệu (Data Packets)
    // Mỗi gói tối đa 128 bytes dữ liệu + 2 bytes checksum = 130 bytes.
    // Packet ID: 0x02 (Data) hoặc 0x08 (End of Data)
    uint16_t total_received = 0;
    bool is_end_packet = false;
    uint64_t start = esp_timer_get_time() / 1000;
    esp_err_t ret = ESP_OK;

    while (!is_end_packet)
    {
        if ((esp_timer_get_time() / 1000) - start > 3000)
        {
            ret = ESP_ERR_TIMEOUT;
            break;
        }

        // Tìm đúng header 0xEF 0x01 (Bỏ qua các byte rác nếu có)
        uint8_t header[9];
        bool synced = false;
        uint64_t sync_start = esp_timer_get_time() / 1000;
        
        while (!synced)
        {
            if ((esp_timer_get_time() / 1000) - sync_start > 1000) {
                ret = ESP_ERR_TIMEOUT;
                break;
            }
            uint8_t b;
            if (uart_read_exact(&b, 1, 100) == ESP_OK) {
                if (b == 0xEF) {
                    if (uart_read_exact(&b, 1, 100) == ESP_OK && b == 0x01) {
                        header[0] = 0xEF;
                        header[1] = 0x01;
                        synced = true;
                    }
                }
            }
        }
        
        if (!synced) {
            ESP_LOGE(TAG, "UpChar Sync timeout! No EF 01 found.");
            break;
        }

        // Đọc 7 byte còn lại của header
        ret = uart_read_exact(&header[2], 7, 500);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "UpChar failed to read remaining header bytes: %d", ret);
            break;
        }

        uint8_t packet_id = header[6];
        uint16_t packet_len = ((uint16_t)header[7] << 8) | header[8];
        if (packet_len < 2 || packet_len > 300)
        {
            ESP_LOGE(TAG, "UpChar Invalid Size: %d", packet_len);
            ret = ESP_ERR_INVALID_SIZE;
            break;
        }

        uint16_t data_len = packet_len - 2; // Trừ 2 bytes checksum

        if (packet_id == 0x08)
            is_end_packet = true; // Gói cuối cùng
        else if (packet_id != 0x02)
        {
            ESP_LOGE(TAG, "UpChar Invalid Packet ID: %02X", packet_id);
            ret = ESP_ERR_INVALID_RESPONSE;
            break;
        }

        // Đọc chính xác phần dữ liệu (Payload + Checksum)
        uint8_t payload[300];
        ret = uart_read_exact(payload, packet_len, 1000);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "UpChar payload read timeout/error: %d", ret);
            break;
        }

        // Kiểm tra Checksum gói tin nhận được từ AS608
        uint16_t received_sum = ((uint16_t)payload[data_len] << 8) | payload[data_len + 1];
        uint16_t calc_sum = calc_checksum(header, 6, 9) + calc_checksum(payload, 0, data_len);
        if (received_sum != calc_sum)
        {
            ESP_LOGE(TAG, "UpChar Checksum fail: recv=0x%04X, calc=0x%04X", received_sum, calc_sum);
            ret = ESP_ERR_INVALID_CRC;
            break;
        }

        // Copy dữ liệu vào buffer đích (tối đa 768 bytes)
        if (total_received + data_len <= 768)
        {
            memcpy(&out_data[total_received], payload, data_len);
            total_received += data_len;
        }
    }

    if (s_pm_lock)
        esp_pm_lock_release(s_pm_lock);

    if (ret == ESP_OK)
    {
        *out_len = total_received;
    }
    return ret;
}

esp_err_t cmd_down_char(uint8_t buffer_id, const uint8_t *in_data, uint16_t len)
{
    if (in_data == NULL || len == 0)
        return ESP_ERR_INVALID_ARG;

    // 1. Gửi lệnh báo cho module chuẩn bị nhận dữ liệu
    CHECK(send_packet(AS608_CMD_DOWN_CHAR, &buffer_id, 1));
    uint8_t buf[16];
    uint8_t code;
    CHECK(receive_ack(buf, sizeof(buf), TIMEOUT_CMD_DEFAULT, &code));
    if (code != AS608_OK)
        return ESP_FAIL;

    // 2. Cắt dữ liệu thành các gói nhỏ (Data packets), thường cấu hình AS608 là 128 hoặc 256 bytes/gói
    uint16_t offset = 0;
    const uint16_t max_payload = 128; // AS608 default packet size is 128

    if (s_pm_lock)
        esp_pm_lock_acquire(s_pm_lock);

    while (offset < len)
    {
        uint16_t chunk = (len - offset > max_payload) ? max_payload : (len - offset);
        bool is_last = (offset + chunk >= len);

        uint8_t pkt[300];
        int idx = 0;

        pkt[idx++] = (uint8_t)(AS608_HEADER >> 8);
        pkt[idx++] = (uint8_t)(AS608_HEADER & 0xFF);
        pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR >> 24);
        pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR >> 16);
        pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR >> 8);
        pkt[idx++] = (uint8_t)(AS608_DEVICE_ADDR & 0xFF);

        // Packet ID: 0x02 cho data thường, 0x08 cho gói cuối cùng
        pkt[idx++] = is_last ? 0x08 : 0x02;

        uint16_t pkt_len = chunk + 2; // Dữ liệu + 2 bytes Checksum
        pkt[idx++] = (uint8_t)(pkt_len >> 8);
        pkt[idx++] = (uint8_t)(pkt_len & 0xFF);

        memcpy(&pkt[idx], &in_data[offset], chunk);
        idx += chunk;

        uint16_t sum = calc_checksum(pkt, 6, idx);
        pkt[idx++] = (uint8_t)(sum >> 8);
        pkt[idx++] = (uint8_t)(sum & 0xFF);

        AS608_LOG_PACKET("TX DATA", pkt, idx);

        int written = uart_write_bytes(s_cfg.uart_port, (const char *)pkt, idx);
        if (written != idx)
        {
            ESP_LOGE(TAG, "UART write packet fail (wrote %d / %d)", written, idx);
            if (s_pm_lock)
                esp_pm_lock_release(s_pm_lock);
            return ESP_FAIL;
        }

        // Đợi UART phần cứng truyền xong trọn vẹn khung 139 bytes ra dây
        uart_wait_tx_done(s_cfg.uart_port, pdMS_TO_TICKS(100));

        offset += chunk;

        // Giãn cách nhỏ 10ms giữa các gói dữ liệu để vi xử lý AS608 kịp chép RAM
        if (!is_last)
        {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    // Sau gói cuối cùng (PID 0x08), AS608 cần 50ms để chốt dữ liệu vào CharBuffer.
    // Thực tế phần cứng AS608 chỉ gửi ACK cho lệnh DownChar ban đầu, KHÔNG gửi ACK sau các gói data.
    vTaskDelay(pdMS_TO_TICKS(50));

    if (s_pm_lock)
        esp_pm_lock_release(s_pm_lock);

    ESP_LOGI(TAG, "Đã truyền xong %d bytes dữ liệu DownChar ra UART", len);
    return ESP_OK;
}

esp_err_t cmd_load_char(uint8_t buffer_id, uint16_t page_id)
{
    uint8_t data[3];
    data[0] = buffer_id;
    data[1] = (uint8_t)(page_id >> 8);
    data[2] = (uint8_t)(page_id & 0xFF);
    CHECK(send_packet(AS608_CMD_LOAD_CHAR, data, 3));

    uint8_t buf[16];
    return receive_ack(buf, sizeof(buf), TIMEOUT_CMD_PROCESS, NULL);
}

void as608_driver_force_wakeup(void)
{
    if (s_irq_sem)
    {
        xSemaphoreGive(s_irq_sem);
    }
}

esp_err_t cmd_read_inf_page(as608_info_page_t *out_info)
{
    static as608_info_page_t s_local_info;
    as608_info_page_t *target = (out_info != NULL) ? out_info : &s_local_info;
    memset(target, 0, sizeof(as608_info_page_t));

    // 1. Gửi lệnh PS_ReadINFpage (0x16): EF 01 FF FF FF FF 01 00 03 16 00 1A
    CHECK(send_packet(AS608_CMD_READ_INF_PAGE, NULL, 0));

    if (s_pm_lock)
    {
        esp_pm_lock_acquire(s_pm_lock);
    }

    uint16_t total_received = 0;
    bool is_end_packet = false;
    uint64_t start_time = esp_timer_get_time() / 1000;
    esp_err_t ret = ESP_OK;

    while (!is_end_packet && total_received < 512)
    {
        if ((esp_timer_get_time() / 1000) - start_time > 3000)
        {
            ESP_LOGE(TAG, "ReadINFpage Timeout!");
            ret = ESP_ERR_TIMEOUT;
            break;
        }

        // Đồng bộ Header 0xEF 0x01
        uint8_t header[9];
        bool synced = false;
        uint64_t sync_start = esp_timer_get_time() / 1000;

        while (!synced)
        {
            if ((esp_timer_get_time() / 1000) - sync_start > 1000)
            {
                ret = ESP_ERR_TIMEOUT;
                break;
            }
            uint8_t b;
            if (uart_read_exact(&b, 1, 100) == ESP_OK)
            {
                if (b == 0xEF)
                {
                    if (uart_read_exact(&b, 1, 100) == ESP_OK && b == 0x01)
                    {
                        header[0] = 0xEF;
                        header[1] = 0x01;
                        synced = true;
                    }
                }
            }
        }

        if (!synced)
        {
            ESP_LOGE(TAG, "ReadINFpage Sync timeout! Khong tim thay EF 01.");
            ret = ESP_ERR_TIMEOUT;
            break;
        }

        // Đọc 7 byte còn lại của header: Address (4) + PID (1) + Length (2)
        ret = uart_read_exact(&header[2], 7, 500);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "ReadINFpage loi doc header: %d", ret);
            break;
        }

        uint8_t packet_id = header[6];
        uint16_t packet_len = ((uint16_t)header[7] << 8) | header[8];

        if (packet_len < 2 || packet_len > 600)
        {
            ESP_LOGE(TAG, "ReadINFpage kich thuoc goi khong hop le: %d", packet_len);
            ret = ESP_ERR_INVALID_SIZE;
            break;
        }

        // Trường hợp 1: Gói phản hồi ACK (PID 0x07)
        if (packet_id == AS608_PID_ACK)
        {
            if (packet_len <= 16)
            {
                uint8_t ack_payload[16];
                ret = uart_read_exact(ack_payload, packet_len, 500);
                if (ret != ESP_OK)
                {
                    break;
                }

                uint8_t confirm_code = ack_payload[0];
                if (confirm_code != AS608_OK && confirm_code != AS608_ACK_DATA_OK)
                {
                    ESP_LOGE(TAG, "ReadINFpage bi tu choi voi ma: 0x%02X", confirm_code);
                    ret = ESP_FAIL;
                    break;
                }
                // ACK báo thành công, chờ các gói Data Packet tiếp theo
                continue;
            }
            else
            {
                // Toàn bộ dữ liệu 512B nằm trực tiếp trong gói ACK
                uint8_t confirm_code = 0;
                ret = uart_read_exact(&confirm_code, 1, 500);
                if (ret != ESP_OK || (confirm_code != AS608_OK && confirm_code != AS608_ACK_DATA_OK))
                {
                    ESP_LOGE(TAG, "ReadINFpage ACK payload ma loi: 0x%02X", confirm_code);
                    ret = ESP_FAIL;
                    break;
                }

                uint16_t data_len = packet_len - 3; // Trừ mã xác nhận và 2 byte Checksum
                if (data_len > 512)
                {
                    data_len = 512;
                }

                ret = uart_read_exact(target->raw_page, data_len, 1000);
                if (ret != ESP_OK)
                {
                    break;
                }

                uint8_t dummy_chk[2];
                uart_read_exact(dummy_chk, 2, 200);

                total_received = data_len;
                is_end_packet = true;
                break;
            }
        }

        // Trường hợp 2: Gói dữ liệu (PID 0x02 hoặc 0x08)
        if (packet_id == AS608_PID_END_DATA)
        {
            is_end_packet = true;
        }
        else if (packet_id != AS608_PID_DATA)
        {
            ESP_LOGE(TAG, "ReadINFpage PID khong hop le: 0x%02X", packet_id);
            ret = ESP_ERR_INVALID_RESPONSE;
            break;
        }

        uint16_t data_len = packet_len - 2; // Trừ 2 byte Checksum
        uint8_t payload[300];
        ret = uart_read_exact(payload, packet_len, 1000);
        if (ret != ESP_OK)
        {
            ESP_LOGE(TAG, "ReadINFpage loi nhan payload: %d", ret);
            break;
        }

        // Kiểm tra Checksum
        uint16_t received_sum = ((uint16_t)payload[data_len] << 8) | payload[data_len + 1];
        uint16_t calc_sum = calc_checksum(header, 6, 9) + calc_checksum(payload, 0, data_len);
        if (received_sum != calc_sum)
        {
            ESP_LOGE(TAG, "ReadINFpage loi Checksum: recv=0x%04X, calc=0x%04X", received_sum, calc_sum);
            ret = ESP_ERR_INVALID_CRC;
            break;
        }

        if (total_received + data_len <= 512)
        {
            memcpy(&target->raw_page[total_received], payload, data_len);
            total_received += data_len;
        }
        else
        {
            uint16_t fit = 512 - total_received;
            memcpy(&target->raw_page[total_received], payload, fit);
            total_received = 512;
        }
    }

    if (s_pm_lock)
    {
        esp_pm_lock_release(s_pm_lock);
    }

    if (ret == ESP_OK && total_received >= 60)
    {
        target->page_len = total_received;

        // Trích xuất các trường theo chuẩn Word (1 Word = 2 Bytes):
        // Word 14 - 17: Byte 28 - 35: Mã sản phẩm (ProductSN) - 8 bytes
        // Word 18 - 21: Byte 36 - 43: Phiên bản phần mềm (SoftwareVersion) - 8 bytes
        // Word 22 - 25: Byte 44 - 51: Tên nhà sản xuất (Manufacturer) - 8 bytes
        // Word 26 - 29: Byte 52 - 59: Tên cảm biến (SensorName) - 8 bytes
        for (int i = 0; i < 8; i++)
        {
            uint8_t c1 = target->raw_page[28 + i];
            target->product_sn[i] = (c1 >= 32 && c1 <= 126) ? (char)c1 : '.';

            uint8_t c2 = target->raw_page[36 + i];
            target->software_version[i] = (c2 >= 32 && c2 <= 126) ? (char)c2 : '.';

            uint8_t c3 = target->raw_page[44 + i];
            target->manufacturer[i] = (c3 >= 32 && c3 <= 126) ? (char)c3 : '.';

            uint8_t c4 = target->raw_page[52 + i];
            target->sensor_name[i] = (c4 >= 32 && c4 <= 126) ? (char)c4 : '.';
        }
        target->product_sn[8] = '\0';
        target->software_version[8] = '\0';
        target->manufacturer[8] = '\0';
        target->sensor_name[8] = '\0';

        ESP_LOGI(TAG, "===============================================");
        ESP_LOGI(TAG, "AS608/AS60x HARDWARE INFORMATION PAGE (%d Bytes)", total_received);
        ESP_LOGI(TAG, "Product SN (Byte 28-35)      : [%s]", target->product_sn);
        ESP_LOGI(TAG, "Software Version (Byte 36-43): [%s]", target->software_version);
        ESP_LOGI(TAG, "Manufacturer (Byte 44-51)    : [%s]", target->manufacturer);
        ESP_LOGI(TAG, "Sensor Name (Byte 52-59)     : [%s]", target->sensor_name);
        ESP_LOGI(TAG, "RAW DUMP First 64 Bytes:");
        ESP_LOG_BUFFER_HEXDUMP(TAG, target->raw_page, 64, ESP_LOG_INFO);
        ESP_LOGI(TAG, "===============================================");
        return ESP_OK;
    }

    ESP_LOGE(TAG, "ReadINFpage that bai! (ret=%d, bytes=%d)", ret, total_received);
    return (ret != ESP_OK) ? ret : ESP_FAIL;
}
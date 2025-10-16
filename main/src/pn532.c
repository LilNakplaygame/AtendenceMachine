#include "pn532.h"
#include <string.h>
#include <driver/i2c_master.h>
#include <esp_log.h>
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

static const char *TAG = "PN532";

// PN532 sử dụng địa chỉ I2C slave 0x24 (7-bit) tương đương với 0x48 (8-bit)
#define PN532_I2C_ADDR7 0x24
#define PN532_PREAMBLE 0x00
#define PN532_STARTCODE1 0x00
#define PN532_STARTCODE2 0xFF
#define PN532_TFI_HOST2PN 0xD4
#define PN532_TFI_PN2HOST 0xD5

static esp_err_t pn532_i2c_send_and_wait_ack(const uint8_t *cmd, size_t cmd_len, int timeout_ms);
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_pn532_dev = NULL;

static const uint8_t PN532_ACK_FRAME[] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};

// Thêm khai báo cho IRQ
#ifdef PN532_IRQ_GPIO
static bool s_irq_initialized = false;

// Hàm kiểm tra trạng thái IRQ - trả về true nếu IRQ đang active (low)
static inline bool pn532_irq_active(void)
{
    return (gpio_get_level(PN532_IRQ_GPIO) == 0);
}

// Hàm khởi tạo IRQ GPIO
static __attribute__((unused)) esp_err_t pn532_irq_init(void)
{
    if (s_irq_initialized)
    {
        return ESP_OK;
    }

    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << PN532_IRQ_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE, // Enable pullup
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE, // Không sử dụng interrupt ESP32, chỉ poll
    };

    esp_err_t ret = gpio_config(&io_conf);
    if (ret == ESP_OK)
    {
        s_irq_initialized = true;
    }
    return ret;
}
#endif

static inline uint8_t lcs_of(uint8_t len) { return (uint8_t)(0x100 - len); }

static inline uint8_t dcs_of(uint8_t tfi, const uint8_t *data, size_t n)
{
    uint8_t sum = tfi;
    for (size_t i = 0; i < n; ++i)
        sum += data[i];
    return (uint8_t)(0x100 - sum);
}

// esp_err_t pn532_i2c_init(void)
// {
//     ESP_LOGI(TAG, "Initializing PN532 I2C interface");

//     // Kiểm tra đã khởi tạo chưa - chỉ cho phép cả hai handle đều NULL
//     ESP_RETURN_ON_FALSE(s_i2c_bus == NULL && s_pn532_dev == NULL, ESP_OK, TAG, "already initialized");

//     // Khởi tạo I2C bus
//     i2c_master_bus_config_t bus_cfg = {
//         .i2c_port = PN532_I2C_PORT,
//         .sda_io_num = PN532_I2C_SDA,
//         .scl_io_num = PN532_I2C_SCL,
//         .clk_source = I2C_CLK_SRC_DEFAULT,
//         .flags.enable_internal_pullup = 1,
//     };
//     ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_i2c_bus), TAG, "bus creation failed");

//     // Khởi tạo thiết bị I2C
//     i2c_device_config_t dev_cfg = {
//         .dev_addr_length = I2C_ADDR_BIT_7,
//         .device_address = PN532_I2C_ADDR7,
//         .scl_speed_hz = I2C_FREQ_HZ,
//     };
//     ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_pn532_dev), TAG, "device creation failed");

// #ifdef PN532_IRQ_GPIO
//     // Khởi tạo GPIO IRQ
//     ESP_RETURN_ON_ERROR(pn532_irq_init(), TAG, "IRQ init failed");
//     ESP_LOGI(TAG, "IRQ pin configured on GPIO %d", PN532_IRQ_GPIO);
// #else
//     ESP_LOGW(TAG, "IRQ pin not defined - will use polling only");
// #endif

// #ifdef PN532_RST_GPIO
//     // Reset cứng PN532 theo đúng tài liệu
//     ESP_LOGI(TAG, "Performing hardware reset on GPIO %d", PN532_RST_GPIO);
//     gpio_set_direction(PN532_RST_GPIO, GPIO_MODE_OUTPUT);
//     gpio_set_level(PN532_RST_GPIO, 1); // Đảm bảo bắt đầu từ HIGH
//     vTaskDelay(pdMS_TO_TICKS(10));
//     gpio_set_level(PN532_RST_GPIO, 0); // Kéo xuống LOW để reset
//     vTaskDelay(pdMS_TO_TICKS(150));    // ≥ 100ms theo tài liệu
//     gpio_set_level(PN532_RST_GPIO, 1); // Thả về HIGH để hoạt động
//     vTaskDelay(pdMS_TO_TICKS(500));    // Đợi khởi động ≥ 400ms
//     ESP_LOGI(TAG, "Hardware reset completed");
// #endif

// #ifdef PN532_IRQ_GPIO
//     // Đợi IRQ (nếu có) báo hiệu PN532 đã sẵn sàng sau khi khởi động
//     // PN532 sẽ kéo IRQ xuống mức thấp khi khởi động hoàn tất
//     int check_time = 0;
//     const int check_interval_ms = 100;
//     const int max_check_time_ms = 1000;

//     while (!pn532_irq_active() && check_time < max_check_time_ms)
//     {
//         vTaskDelay(pdMS_TO_TICKS(check_interval_ms));
//         check_time += check_interval_ms;
//     }

//     if (pn532_irq_active())
//     {
//         ESP_LOGI(TAG, "PN532 IRQ active after %d ms - device ready", check_time);
//     }
//     else
//     {
//         ESP_LOGW(TAG, "IRQ not active after %d ms - continuing anyway", max_check_time_ms);
//     }
// #endif

//     // Gửi chuỗi đồng bộ (wakeup) - quan trọng sau reset
//     uint8_t wakeup_seq[3] = {0x00, 0x00, 0xFF};
//     esp_err_t txr = i2c_master_transmit(s_pn532_dev, wakeup_seq, sizeof(wakeup_seq), 100);
//     if (txr != ESP_OK)
//     {
//         ESP_LOGW(TAG, "Wake sequence failed: %s", esp_err_to_name(txr));
//     }
//     else
//     {
//         ESP_LOGI(TAG, "Wake sequence sent successfully");
//     }
//     vTaskDelay(pdMS_TO_TICKS(20));

//     // SAM Configuration - thiết lập chip ở chế độ Normal
//     const uint8_t cmd_samconfig[] = {0x14, 0x01, 0x00, 0x00}; // SAMConfiguration, Normal Mode, No timeout, No IRQ
//     ESP_LOGI(TAG, "Configuring PN532 SAM...");
//     esp_err_t ret = pn532_i2c_send_and_wait_ack(cmd_samconfig, sizeof(cmd_samconfig), 1000);

//     if (ret != ESP_OK)
//     {
//         ESP_LOGW(TAG, "SAM configuration failed: %s - retrying with timeout", esp_err_to_name(ret));

//         // Thử lại với timeout dài hơn
//         vTaskDelay(pdMS_TO_TICKS(100));
//         ret = pn532_i2c_send_and_wait_ack(cmd_samconfig, sizeof(cmd_samconfig), 2000);

//         if (ret != ESP_OK)
//         {
//             ESP_LOGE(TAG, "SAM configuration failed again: %s", esp_err_to_name(ret));
//             return ret;
//         }
//     }

//     ESP_LOGI(TAG, "PN532 initialized successfully");
//     return ESP_OK;
// }

// Sửa lại hàm wait_ready để sử dụng IRQ nếu có
// static esp_err_t pn532_i2c_wait_ready(int timeout_ms)
// {
//     if (!s_pn532_dev)
//     {
//         return ESP_ERR_INVALID_STATE;
//     }

// #ifdef PN532_IRQ_GPIO
//     if (s_irq_initialized)
//     {
//         // Sử dụng IRQ để đợi PN532 sẵn sàng - hiệu quả hơn polling
//         TickType_t start = xTaskGetTickCount();
//         const TickType_t wait_ticks = pdMS_TO_TICKS(timeout_ms);

//         ESP_LOGD(TAG, "Waiting for IRQ (active low)");

//         // Đợi cho đến khi IRQ kích hoạt (mức thấp) hoặc hết timeout
//         while (!pn532_irq_active())
//         {
//             if ((xTaskGetTickCount() - start) > wait_ticks)
//             {
//                 ESP_LOGW(TAG, "IRQ wait timeout after %d ms", timeout_ms);
//                 return ESP_ERR_TIMEOUT;
//             }
//             vTaskDelay(pdMS_TO_TICKS(5));
//         }

//         ESP_LOGD(TAG, "IRQ active - PN532 ready");
//         return ESP_OK;
//     }
// #endif

//     // Fallback to polling if IRQ not available
//     ESP_LOGD(TAG, "Using status byte polling (no IRQ)");

//     TickType_t start = xTaskGetTickCount();
//     uint8_t status_byte;

//     do
//     {
//         esp_err_t ret = i2c_master_receive(s_pn532_dev, &status_byte, 1, 50);
//         if (ret == ESP_OK)
//         {
//             if (status_byte & 0x01)
//             { // RDY bit set
//                 ESP_LOGD(TAG, "Status byte indicates ready: 0x%02X", status_byte);
//                 return ESP_OK;
//             }
//         }
//         vTaskDelay(pdMS_TO_TICKS(10));
//     } while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(timeout_ms));

//     ESP_LOGW(TAG, "Status polling timeout after %d ms", timeout_ms);
//     return ESP_ERR_TIMEOUT;
// }

// // *** SỬA LẠI HÀM INIT THEO ĐÚNG TÀI LIỆU ***
// esp_err_t pn532_i2c_init(void)
// {
//     if (s_i2c_bus != NULL || s_pn532_dev != NULL)
//     {
//         ESP_LOGW(TAG, "Already inited");
//         return ESP_OK;
//     }

//     i2c_master_bus_config_t bus_cfg = {
//         .i2c_port = PN532_I2C_PORT,
//         .sda_io_num = PN532_I2C_SDA,
//         .scl_io_num = PN532_I2C_SCL,
//         .clk_source = I2C_CLK_SRC_DEFAULT,
//         // **QUAN TRỌNG**: Tắt pull-up nội bộ và dùng điện trở kéo lên 4.7kΩ bên ngoài.
//         .flags.enable_internal_pullup = 1,
//     };
//     ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_i2c_bus), TAG, "bus creation failed");

//     i2c_device_config_t dev_cfg = {
//         .dev_addr_length = I2C_ADDR_BIT_7,
//         .device_address = PN532_I2C_ADDR7,
//         .scl_speed_hz = 100000,
//     };
//     ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_pn532_dev), TAG, "device creation failed");

// #ifdef PN532_RST_GPIO
//     gpio_set_direction(PN532_RST_GPIO, GPIO_MODE_OUTPUT);
//     gpio_set_level(PN532_RST_GPIO, 0);
//     vTaskDelay(pdMS_TO_TICKS(10));
//     gpio_set_level(PN532_RST_GPIO, 1);
//     vTaskDelay(pdMS_TO_TICKS(100)); // Đợi chip khởi động sau khi reset cứng
// #endif

//     // Logic init mới: Gửi lệnh SAMConfiguration để đánh thức và cấu hình chip
//     // Tham khảo tài liệu PN532, trang 89, mục 7.2.10
//     const uint8_t cmd_samconfig[] = {0x14, 0x01}; // Command: SAMConfiguration, Mode: Normal
//     ESP_LOGI(TAG, "Waking up PN532 with SAMConfiguration...");
//     ESP_RETURN_ON_ERROR(pn532_i2c_send_and_wait_ack(cmd_samconfig, sizeof(cmd_samconfig), 1000), TAG, "Wake up failed");

//     ESP_LOGI(TAG, "PN532 Initialized Successfully");
//     return ESP_OK;
// }

// *** SỬA LẠI KÍCH THƯỚC BỘ ĐỆM VÀ LOGIC TRUYỀN DỮ LIỆU ***
esp_err_t pn532_i2c_send_command(const uint8_t *cmd, size_t cmd_len, int timeout_ms)
{
    if (!s_pn532_dev || !cmd || cmd_len > 254) // cmd_len tối đa là 254 (1 byte mã lệnh + 253 data)
        return ESP_ERR_INVALID_ARG;

    // Kích thước của Data Field (TFI + command)
    const uint8_t len = (uint8_t)(cmd_len + 1);
    const uint8_t lcs = lcs_of(len);
    const uint8_t dcs = dcs_of(PN532_TFI_HOST2PN, cmd, cmd_len);

    // Kích thước khung truyền đi = 6 (header) + cmd_len + 2 (dcs, postamble)
    size_t frame_len = 6 + cmd_len + 2;
    uint8_t frame[frame_len]; // Dùng VLA để tối ưu bộ nhớ

    frame[0] = PN532_PREAMBLE;
    frame[1] = PN532_STARTCODE1;
    frame[2] = PN532_STARTCODE2;
    frame[3] = len;
    frame[4] = lcs;
    frame[5] = PN532_TFI_HOST2PN;
    memcpy(&frame[6], cmd, cmd_len);
    frame[6 + cmd_len] = dcs;
    frame[6 + cmd_len + 1] = 0x00; // Postamble

    esp_err_t ret = i2c_master_transmit(s_pn532_dev, frame, frame_len, timeout_ms);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "i2c_master_transmit failed: %s", esp_err_to_name(ret));
    }
    return ret;
}

// *** HÀM MỚI: TÁCH BIỆT LOGIC ĐỢI SẴN SÀNG VÀ ĐỌC ACK ***
static esp_err_t pn532_i2c_wait_ready(int timeout_ms)
{
    if (!s_pn532_dev)
    {
        return ESP_ERR_INVALID_STATE;
    }

#ifdef PN532_IRQ_GPIO
    if (s_irq_initialized)
    {
        // Sử dụng IRQ để đợi PN532 sẵn sàng - hiệu quả hơn polling
        TickType_t start = xTaskGetTickCount();
        const TickType_t wait_ticks = pdMS_TO_TICKS(timeout_ms);

        ESP_LOGD(TAG, "Waiting for IRQ (active low)");

        // Đợi cho đến khi IRQ kích hoạt (mức thấp) hoặc hết timeout
        while (!pn532_irq_active())
        {
            if ((xTaskGetTickCount() - start) > wait_ticks)
            {
                ESP_LOGW(TAG, "IRQ wait timeout after %d ms", timeout_ms);
                return ESP_ERR_TIMEOUT;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }

        ESP_LOGD(TAG, "IRQ active - PN532 ready");
        return ESP_OK;
    }
#endif

    // Fallback to polling if IRQ not available
    ESP_LOGD(TAG, "Using status byte polling (no IRQ)");

    TickType_t start = xTaskGetTickCount();
    uint8_t status_byte;

    do
    {
        esp_err_t ret = i2c_master_receive(s_pn532_dev, &status_byte, 1, 50);
        if (ret == ESP_OK)
        {
            if (status_byte & 0x01)
            { // RDY bit set
                ESP_LOGD(TAG, "Status byte indicates ready: 0x%02X", status_byte);
                return ESP_OK;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    } while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(timeout_ms));

    ESP_LOGW(TAG, "Status polling timeout after %d ms", timeout_ms);
    return ESP_ERR_TIMEOUT;
}

// Phiên bản sửa lỗi của hàm pn532_i2c_read_ack

static esp_err_t pn532_i2c_read_ack(int timeout_ms)
{
    if (!s_pn532_dev)
    {
        return ESP_ERR_INVALID_STATE;
    }

    // Buffer bây giờ cần 7 byte để chứa status byte (1) + 6 byte ACK
    uint8_t read_buffer[1 + sizeof(PN532_ACK_FRAME)];

    // 1. Đọc toàn bộ 7 byte
    esp_err_t ret = i2c_master_receive(s_pn532_dev, read_buffer, sizeof(read_buffer), timeout_ms);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to read data for ACK frame: %s", esp_err_to_name(ret));
        return ret;
    }

    // 2. Kiểm tra status byte đầu tiên. Nó phải là 0x01 (RDY = 1).
    if (read_buffer[0] != 0x01)
    {
        ESP_LOGE(TAG, "PN532 not ready, status byte: 0x%02X", read_buffer[0]);
        return ESP_ERR_INVALID_RESPONSE;
    }

    // 3. So sánh 6 byte còn lại với khung ACK chuẩn
    if (memcmp(&read_buffer[1], PN532_ACK_FRAME, sizeof(PN532_ACK_FRAME)) != 0)
    {
        ESP_LOGE(TAG, "Invalid ACK frame received after status byte");
        // In ra buffer nhận được để debug
        ESP_LOG_BUFFER_HEX(TAG, read_buffer, sizeof(read_buffer));
        return ESP_FAIL;
    }

    return ESP_OK;
}
// *** SỬA LẠI HOÀN TOÀN LOGIC ĐỌC RESPONSE ***
// Đọc 1 frame phản hồi PN532 qua I2C theo cách "đọc 6 byte đầu" (status + 00 00 FF LEN LCS)
esp_err_t pn532_i2c_read_response(uint8_t *out_frame, size_t *out_len, int timeout_ms)
{
    if (!s_pn532_dev || !out_frame || !out_len)
        return ESP_ERR_INVALID_ARG;

    // 1) Đợi PN532 báo sẵn sàng (IRQ/poll)
    ESP_RETURN_ON_ERROR(pn532_i2c_wait_ready(timeout_ms), TAG, "Timeout waiting for response ready");

    // 2) Đọc MỘT MẠCH với upper bound 263 byte
    //    [status][00][00][FF][LEN][LCS][TFI+DATA (<=255)][DCS][00]
    enum
    {
        PN532_MAX_TOTAL = 263
    };
    uint8_t buf[PN532_MAX_TOTAL];

    ESP_RETURN_ON_ERROR(
        i2c_master_receive(s_pn532_dev, buf, sizeof(buf), timeout_ms),
        TAG, "Burst read failed");

    // 3) Parse phần đầu
    uint8_t status = buf[0];
    if ((status & 0x01) == 0)
    {
        ESP_LOGE(TAG, "PN532 not ready, status=0x%02X", status);
        return ESP_ERR_INVALID_STATE;
    }

    if (!(buf[1] == 0x00 && buf[2] == 0x00 && buf[3] == 0xFF))
    {
        ESP_LOGE(TAG, "Invalid start code: %02X %02X %02X", buf[1], buf[2], buf[3]);
        return ESP_FAIL;
    }

    uint8_t len = buf[4];
    uint8_t lcs = buf[5];
    if ((uint8_t)(len + lcs) != 0x00)
    {
        ESP_LOGE(TAG, "LEN/LCS invalid: LEN=%02X LCS=%02X", len, lcs);
        return ESP_FAIL;
    }

    // ACK frame: 00 00 FF 00 FF 00
    if (len == 0x00)
    {
        // cần đủ 1(status)+5(prefix)+1(post) = 7 byte đầu tiên để xác nhận
        if (sizeof(buf) < 7)
            return ESP_FAIL; // lý thuyết không xảy ra
        uint8_t post = buf[6];
        if (post != 0x00)
        {
            ESP_LOGE(TAG, "ACK postamble invalid: %02X", post);
            return ESP_FAIL;
        }
        size_t need = 7; // [status][00 00 FF 00 FF][00]
        if (*out_len < need)
            return ESP_ERR_NO_MEM;
        memcpy(out_frame, buf, need);
        *out_len = need;
        ESP_LOGD(TAG, "ACK frame received");
        return ESP_OK;
    }

    // 4) Với frame dữ liệu bình thường:
    //    Tổng độ dài THỰC SỰ cần: 1 + 3 + 2 + len + 1 + 1 = len + 8
    size_t need = (size_t)len + 8; // status + preamble/start + LEN/LCS + (TFI+DATA) + DCS + post
    if (need > sizeof(buf))
    {
        ESP_LOGE(TAG, "Frame length too large: need=%u", (unsigned)need);
        return ESP_FAIL;
    }

    // 5) Kiểm tra DCS & postamble trong chính 'buf'
    // Layout: buf[0]=status, buf[1..3]=00 00 FF, buf[4]=LEN, buf[5]=LCS
    //         TFI+DATA: buf[6 .. 6+len-1]
    //         DCS:      buf[6+len]
    //         post:     buf[6+len+1]
    uint8_t *tfi_and_data = &buf[6];
    uint8_t dcs = buf[6 + len];
    uint8_t postamble = buf[6 + len + 1];

    if (postamble != 0x00)
    {
        ESP_LOGE(TAG, "Invalid postamble: %02X", postamble);
        return ESP_FAIL;
    }

    uint32_t sum = 0;
    for (uint32_t i = 0; i < len; ++i)
        sum += tfi_and_data[i];
    if (((sum + dcs) & 0xFF) != 0x00)
    {
        ESP_LOGE(TAG, "DCS invalid (sum=%02X, DCS=%02X)", (unsigned)(sum & 0xFF), dcs);
        return ESP_FAIL;
    }

    // (Optional) Error frame: TFI=0x7F
    if (tfi_and_data[0] == 0x7F)
    {
        ESP_LOGE(TAG, "PN532 Error frame (TFI=0x7F). RespCode=%02X", (len >= 2) ? tfi_and_data[1] : 0xFF);
        // vẫn trả frame để caller quyết định
    }

    // 6) Xuất đúng độ dài thực tế
    if (*out_len < need)
        return ESP_ERR_NO_MEM;
    memcpy(out_frame, buf, need);
    *out_len = need;
    return (tfi_and_data[0] == 0x7F) ? ESP_FAIL : ESP_OK;
}

// *** HÀM WRAPPER ĐÃ ĐÚNG ***
static esp_err_t pn532_i2c_send_and_wait_ack(const uint8_t *cmd, size_t cmd_len, int timeout_ms)
{
    ESP_RETURN_ON_ERROR(pn532_i2c_send_command(cmd, cmd_len, timeout_ms), TAG, "send_command failed");
    ESP_RETURN_ON_ERROR(pn532_i2c_wait_ready(timeout_ms), TAG, "wait_ready for ACK failed");
    ESP_RETURN_ON_ERROR(pn532_i2c_read_ack(timeout_ms), TAG, "read_ack failed");
    return ESP_OK;
}

// *** HÀM NÀY GIỜ ĐÃ CÓ THỂ CHẠY ĐƯỢC ***
esp_err_t pn532_i2c_get_firmware_version(uint32_t *out_ver)
{
    if (!out_ver)
        return ESP_ERR_INVALID_ARG;

    const uint8_t cmd[] = {0x02}; // GetFirmwareVersion
    ESP_RETURN_ON_ERROR(pn532_i2c_send_and_wait_ack(cmd, sizeof(cmd), 1000), TAG, "send_and_wait_ack failed");

    uint8_t frame[32]; // Buffer đủ lớn cho response
    size_t flen = sizeof(frame);
    ESP_RETURN_ON_ERROR(pn532_i2c_read_response(frame, &flen, 1000), TAG, "read_response failed");

    // Dữ liệu thực sự bắt đầu sau status byte (1) + header (6) + TFI/response_code (2)
    // Status byte = frame[0], TFI = frame[6], response_code = frame[7]
    const uint8_t *response_data = &frame[8]; // +1 do có status byte ở đầu

    if (frame[6] != PN532_TFI_PN2HOST || frame[7] != (cmd[0] + 1))
    {
        ESP_LOGE(TAG, "Unexpected TFI/RESP: TFI=0x%02X RESP=0x%02X", frame[6], frame[7]);
        return ESP_FAIL;
    }

    uint8_t ic = response_data[0];
    uint8_t ver = response_data[1];
    uint8_t rev = response_data[2];
    uint8_t support = response_data[3];
    *out_ver = ((uint32_t)ic << 24) | ((uint32_t)ver << 16) | ((uint32_t)rev << 8) | (uint32_t)support;
    ESP_LOGI(TAG, "FW: IC=0x%02X, Ver=%u, Rev=%u, Support=0x%02X", ic, ver, rev, support);
    return ESP_OK;
}

esp_err_t pn532_i2c_init(void)
{
    if (s_i2c_bus != NULL || s_pn532_dev != NULL)
    {
        ESP_LOGW(TAG, "Already inited");
        return ESP_OK;
    }

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = PN532_I2C_PORT,
        .sda_io_num = PN532_I2C_SDA,
        .scl_io_num = PN532_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .flags.enable_internal_pullup = 1,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_i2c_bus), TAG, "bus creation failed");

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_7,
        .device_address = PN532_I2C_ADDR7,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_pn532_dev), TAG, "device creation failed");

#ifdef PN532_IRQ_GPIO
    // Khởi tạo GPIO IRQ
    ESP_RETURN_ON_ERROR(pn532_irq_init(), TAG, "IRQ init failed");
    ESP_LOGI(TAG, "IRQ pin configured on GPIO %d", PN532_IRQ_GPIO);
#else
    ESP_LOGW(TAG, "IRQ pin not defined - will use polling only");
#endif

#ifdef PN532_RST_GPIO
    gpio_set_direction(PN532_RST_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(PN532_RST_GPIO, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PN532_RST_GPIO, 1);
    vTaskDelay(pdMS_TO_TICKS(100)); // Đợi chip khởi động sau khi reset cứng
#endif

    // Logic init mới: Gửi lệnh SAMConfiguration để đánh thức và cấu hình chip
    const uint8_t cmd_samconfig[] = {0x14, 0x01}; // Command: SAMConfiguration, Mode: Normal
    ESP_LOGI(TAG, "Waking up PN532 with SAMConfiguration...");
    ESP_RETURN_ON_ERROR(pn532_i2c_send_and_wait_ack(cmd_samconfig, sizeof(cmd_samconfig), 1000), TAG, "Wake up failed");

    ESP_LOGI(TAG, "PN532 Initialized Successfully");
    return ESP_OK;
}
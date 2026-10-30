#include "SDcard.h"
#include <string.h>
#include <errno.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include <dirent.h>

static const char *TAG = "SDcard";
static SemaphoreHandle_t sd_mutex = NULL;
static sdmmc_card_t *s_card = NULL;
static const char *s_sd_path = "/sdcard";

void SDCard_Lock()
{
    if (sd_mutex != NULL)
        xSemaphoreTake(sd_mutex, portMAX_DELAY);
}

void SDcard_Unlock()
{
    if (sd_mutex != NULL)
        xSemaphoreGive(sd_mutex);
}

#include "driver/gpio.h"
#include "esp_rom_sys.h"

static void sdcard_force_cs_idle(void)
{
    // Khóa mức HIGH cho SD CS, kích hoạt Pull-up nội chống trôi bus
    gpio_config_t cs_conf = {
        .pin_bit_mask = (1ULL << SDCARD_CS),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cs_conf);
    gpio_set_level(SDCARD_CS, 1);
}

esp_err_t SDcard_Remount(void)
{
    SDCard_Lock();
    ESP_LOGW(TAG, "Loi the nho! Dang thu re-mount lai qua SDSPI...");

    if (s_card != NULL)
    {
        esp_vfs_fat_sdcard_unmount(s_sd_path, s_card);
        s_card = NULL;
    }

    sdcard_force_cs_idle();
    vTaskDelay(pdMS_TO_TICKS(300));

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024};

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = SDCARD_CS;
    slot_config.host_id = SPI2_HOST;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 20000; // 20 MHz: SDSPI_FREQ_DEFAULT chuẩn để đọc file WAV và Sheet tức thì
    host.slot = SPI2_HOST;
    host.command_timeout_ms = 1000;

    esp_err_t err = esp_vfs_fat_sdspi_mount(s_sd_path, &host, &slot_config, &mount_config, &s_card);
    if (err == ESP_OK)
    {
        ESP_LOGI(TAG, "Re-mount the nho thanh cong!");
    }
    else
    {
        ESP_LOGE(TAG, "Re-mount the nho that bai: %s", esp_err_to_name(err));
        sdcard_force_cs_idle();
    }

    SDcard_Unlock();
    return err;
}

esp_err_t SDcard_Init()
{
    if (sd_mutex == NULL)
    {
        sd_mutex = xSemaphoreCreateMutex();
    }
    esp_err_t err = ESP_FAIL;

    // 1. Khóa chắc chân CS ở mức HIGH và chờ 300ms cho nguồn 3.3V và thẻ ổn định (như Arduino)
    sdcard_force_cs_idle();
    vTaskDelay(pdMS_TO_TICKS(300));

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = 5,
        .allocation_unit_size = 16 * 1024};

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = SDCARD_CS;
    slot_config.host_id = SPI2_HOST;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.max_freq_khz = 20000; // 20 MHz: SDSPI_FREQ_DEFAULT chuẩn để đọc file WAV và Sheet tức thì
    host.slot = SPI2_HOST;
    host.command_timeout_ms = 1000;

    const int max_retries = 3;
    for (int retry = 1; retry <= max_retries; retry++)
    {
        s_card = NULL;
        err = esp_vfs_fat_sdspi_mount(s_sd_path, &host, &slot_config, &mount_config, &s_card);
        if (err == ESP_OK)
        {
            ESP_LOGI(TAG, "SD card mounted thanh cong tai %s (lan thu %d)", s_sd_path, retry);
            break;
        }

        sdcard_force_cs_idle();
        ESP_LOGW(TAG, "Mount the SD lan %d/%d that bai (%s). Thu lai sau 200ms...",
                 retry, max_retries, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "Failed to mount filesystem sau %d lan thu.", max_retries);
        return err;
    }
    sdmmc_card_print_info(stdout, s_card);

    const char *sheets_dir = "/sdcard/sheets";
    struct stat st = {0};
    if (stat(sheets_dir, &st) == -1)
    {
        ESP_LOGI(TAG, "Creating directory: %s", sheets_dir);
        mkdir(sheets_dir, 0755); // Bỏ qua lỗi mkdir nếu có
    }
    return err;
}

bool SDcard_file_exists(const char *path)
{
    struct stat st;
    SDCard_Lock();
    bool exists = (stat(path, &st) == 0);
    SDcard_Unlock();
    return exists;
}

long SDcard_GetSize(const char *path)
{
    SDCard_Lock();
    struct stat st;
    long size = -1;
    if (stat(path, &st) == 0)
    {
        size = st.st_size;
    }
    else
    {
        ESP_LOGE(TAG, "Failed to get file size: %s", path);
    }
    SDcard_Unlock();
    return size;
}

esp_err_t SDcard_Read(const char *path, uint8_t *chunk_buffer, uint32_t offset, size_t chunk_size)
{
    SDCard_Lock();
    FILE *f = fopen(path, "rb");
    if (!f)
    {
        ESP_LOGW(TAG, "Open file failed: %s. Phat hien the bi rut ra hoac loi mount, dang thu Remount...", path);
        SDcard_Unlock();

        // Tự động Re-mount nếu thẻ vừa được rút ra cắm lại
        if (SDcard_Remount() == ESP_OK)
        {
            SDCard_Lock();
            f = fopen(path, "rb");
            if (!f)
            {
                ESP_LOGE(TAG, "Mo lai file van that bai sau khi Remount: %s", path);
                SDcard_Unlock();
                return ESP_FAIL;
            }
        }
        else
        {
            return ESP_FAIL;
        }
    }
    fseek(f, offset, SEEK_SET);
    fread(chunk_buffer, 1, chunk_size, f);
    fclose(f);
    SDcard_Unlock();
    return ESP_OK;
}

esp_err_t SDcard_Delete(const char *path)
{
    if (path == NULL)
        return ESP_ERR_INVALID_ARG;
    SDCard_Lock();
    int res = remove(path);
    if (res != 0)
    {
        ESP_LOGE(TAG, "Loi xoa file %s. Ma loi: %d - %s", path, errno, strerror(errno));
        SDcard_Unlock();
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Da xoa file: %s", path);
    SDcard_Unlock();
    return ESP_OK;
}

static esp_err_t SDcard_list_internal(const char *base_path, int depth)
{
    // BẢO VỆ RTOS: Chống đệ quy vô hạn gây tràn Stack
    if (depth > 3)
        return ESP_OK;

    char full_path[128];
    struct dirent *entry;
    DIR *dir = opendir(base_path);
    if (!dir)
        return ESP_FAIL;

    while ((entry = readdir(dir)) != NULL)
    {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        snprintf(full_path, sizeof(full_path), "%s/%.32s", base_path, entry->d_name);
        for (int i = 0; i < depth; i++)
            printf("  ");

        if (entry->d_type == DT_DIR)
        {
            printf("📁 %s/\n", entry->d_name);
            SDcard_list_internal(full_path, depth + 1);
        }
        else
        {
            printf("📄 %s\n", entry->d_name);
        }
    }
    closedir(dir);
    return ESP_OK;
}

esp_err_t SDcard_list(const char *base_path)
{
    SDCard_Lock();
    esp_err_t res = SDcard_list_internal(base_path, 0);
    SDcard_Unlock();
    return res;
}

esp_err_t SDcard_RotateLogIfNeeded(const char *file_path, const char *backup_path, long max_size)
{
    struct stat st;
    esp_err_t err = ESP_OK;
    SDCard_Lock();
    if (stat(file_path, &st) == 0 && st.st_size >= max_size)
    {
        ESP_LOGW(TAG, "File %s dat %ld bytes. Tien hanh Rotate...", file_path, st.st_size);
        remove(backup_path);
        if (rename(file_path, backup_path) == 0)
        {
            ESP_LOGI(TAG, "Rotate log thanh cong!");
        }
        else
        {
            ESP_LOGE(TAG, "Loi doi ten file! Ma loi: %d", errno);
            err = ESP_FAIL;
        }
    }
    SDcard_Unlock();
    return err;
}

// TỐI ƯU HÓA ĐỈNH CAO: Không đọc lùi 1 byte nữa mà dùng Buffer đọc từng mảng 128 bytes để siêu nhanh
long SDcard_GetOffsetOfLastLines(const char *path, int line_count)
{
    SDCard_Lock();
    FILE *f = fopen(path, "r");
    if (!f)
    {
        SDcard_Unlock();
        return 0;
    }

    fseek(f, 0, SEEK_END);
    long file_size = ftell(f);
    if (file_size == 0)
    {
        fclose(f);
        SDcard_Unlock();
        return 0;
    }

    long pos = file_size;
    int count = 0;
    char buffer[128];

    while (pos > 0 && count <= line_count)
    {
        long read_size = (pos > sizeof(buffer)) ? sizeof(buffer) : pos;
        pos -= read_size;
        fseek(f, pos, SEEK_SET);
        fread(buffer, 1, read_size, f);

        for (long i = read_size - 1; i >= 0; i--)
        {
            if (buffer[i] == '\n')
            {
                count++;
                if (count > line_count)
                {
                    pos += i + 1; // Vị trí ngay sau dấu xuống dòng cuối cùng cần lấy
                    break;
                }
            }
        }
    }

    if (pos < 0)
        pos = 0;
    fclose(f);
    SDcard_Unlock();
    return pos;
}

esp_err_t SDcard_Rename(const char *old_path, const char *new_path)
{
    if (!old_path || !new_path)
        return ESP_ERR_INVALID_ARG;
    SDCard_Lock();
    int res = rename(old_path, new_path);
    if (res != 0)
    {
        ESP_LOGE(TAG, "Doi ten THAT BAI. Ma loi: %d", errno);
        SDcard_Unlock();
        return ESP_FAIL;
    }
    SDcard_Unlock();
    return ESP_OK;
}
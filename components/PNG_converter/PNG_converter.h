#ifndef PNG_CONVERTER_H
#define PNG_CONVERTER_H

/*
 * @brief Chuyển đổi file PNG trên thẻ SD thành file BIN (RGB565)
 * * @param input_path Đường dẫn đầy đủ đến file PNG đầu vào (ví dụ: "/sdcard/image.png")
 * @param output_path Đường dẫn đầy đủ đến file BIN đầu ra (ví dụ: "/sdcard/image.bin")
 */
void convert_png_to_bin_on_sd(const char *input_path, const char *output_path);

#endif // PNG_CONVERTER_H
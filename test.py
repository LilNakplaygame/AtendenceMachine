import serial
import time
import sys

# Cấu hình cổng Serial
PORT = 'COM3'
BAUDRATE = 112500  # Tốc độ truyền (phải khớp với thiết bị gửi)
TIMEOUT = 1      # Thời gian chờ đọc (giây)

def listen_uart():
    try:
        # Khởi tạo kết nối Serial
        ser = serial.Serial(
            port=PORT,
            baudrate=BAUDRATE,
            timeout=TIMEOUT
        )
        
        print(f"--- Đang lắng nghe dữ liệu từ {PORT} ---")
        print(f"--- Tốc độ: {BAUDRATE} baud ---")
        print("Nhấn Ctrl + C để dừng chương trình.\n")

        # Vòng lặp vô hạn để đợi dữ liệu
        while True:
            # Kiểm tra xem có dữ liệu trong bộ đệm không
            if ser.in_waiting > 0:
                # Đọc dữ liệu (đọc theo dòng cho đến khi gặp ký tự xuống dòng \n)
                # Nếu thiết bị gửi không gửi \n, hãy dùng ser.read()
                data_bytes = ser.readline()
                
                try:
                    # Giải mã bytes sang string (utf-8) và xóa khoảng trắng thừa
                    data_str = data_bytes.decode('utf-8').strip()
                    if data_str:
                        print(f"Đã nhận: {data_str}")
                except UnicodeDecodeError:
                    # Nếu dữ liệu không phải dạng text chuẩn, in ra dạng raw bytes
                    print(f"Đã nhận (raw bytes): {data_bytes}")

            # Nghỉ một chút để giảm tải CPU (tùy chọn)
            time.sleep(0.01)

    except serial.SerialException as e:
        print(f"Lỗi: Không thể mở cổng {PORT}. Có thể cổng đang bận hoặc không tồn tại.")
        print(f"Chi tiết: {e}")

    except KeyboardInterrupt:
        print("\nĐã dừng chương trình bởi người dùng.")

    finally:
        # Đảm bảo đóng cổng khi thoát
        if 'ser' in locals() and ser.is_open:
            ser.close()
            print("Đã đóng cổng Serial.")

if __name__ == "__main__":
    listen_uart()
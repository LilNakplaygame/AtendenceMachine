# D:/Attendance_Machine/AtendenceMachine/components/qrcode/CMakeLists.txt

# Khai báo các file nguồn .c và thư mục chứa file .h của thư viện QR Code
idf_component_register(SRCS "qrcode.c"
                       INCLUDE_DIRS "include")
component_compile_options(-Wno-unknown-pragmas -Wno-type-limits)
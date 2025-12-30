# Tìm tất cả file .c và .cpp trong thư mục hiện tại và các thư mục con
file(GLOB_RECURSE SOURCES "*.c" "*.cpp")

# Đăng ký component
idf_component_register(
    SRCS ${SOURCES}
    INCLUDE_DIRS "." 
)
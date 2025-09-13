idf_component_register(
    SRCS "littlefs_logger.c"
    INCLUDE_DIRS "include"
    REQUIRES "fatfs" "json" "joltwallet__littlefs"
)

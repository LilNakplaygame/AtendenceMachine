idf_component_register(
    SRCS "littlefs_loggers.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES nvs_flash littlefs)

# Collect all source files from src directory
file(GLOB_RECURSE SOURCES "src/*.c" "src/*.cpp")
list(APPEND SOURCES "main.c")
idf_component_register(
    SRCS ${SOURCES}
    INCLUDE_DIRS "." "inc"
     EMBED_FILES
        web_server/wifi_manager.html
        web_server/members.html
        web_server/style.css
        web_server/favicon.ico
    EMBED_TXTFILES
        cert_ca.pem
)

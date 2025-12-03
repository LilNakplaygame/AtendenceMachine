idf_component_register(SRCS "http_cli.c"
                    INCLUDE_DIRS "include"
                    REQUIRES esp_http_client esp-tls json 
                    EMBED_TXTFILES "certs/openai_root_cert.pem")

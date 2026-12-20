idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES rfm95w driver esp_timer
)

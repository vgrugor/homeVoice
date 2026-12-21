# Екран ST7735S (1,8", 128×160) через esp_lcd + LVGL. Сам інтерфейс — у компоненті ui.
idf_component_register(
    SRCS "display.c"
    INCLUDE_DIRS "include"
    REQUIRES ui
    PRIV_REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_driver_ledc esp_timer freertos lvgl__lvgl
    EMBED_FILES "${COMPONENT_DIR}/../../assets/fonts/Montserrat-SemiBold.ttf"
)

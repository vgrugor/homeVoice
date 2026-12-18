# Слово активації «Alexa»: ESP-SR WakeNet9 на потоці з мікрофона.
idf_component_register(
    SRCS "wakeword.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common
    PRIV_REQUIRES audio freertos esp_timer espressif__esp-sr
)

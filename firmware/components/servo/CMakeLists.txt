# Сервопривід SG90, що нахиляє Голову: кут → імпульси MCPWM. Куди й коли рухатися — у компоненті head.
idf_component_register(
    SRCS "servo.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_mcpwm
)

# Мікрофон ICS-43434 (I2S RX) і підсилювач MAX98357A (I2S TX) на двох окремих портах I2S.
idf_component_register(
    SRCS "audio.c"
    INCLUDE_DIRS "include"
    REQUIRES freertos esp_common
    PRIV_REQUIRES esp_driver_i2s esp_timer heap
)

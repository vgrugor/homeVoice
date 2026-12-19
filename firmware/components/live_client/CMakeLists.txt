# З'єднання з Gemini Live на платі: WebSocket через TLS поверх ядра протоколу (компонент live).
idf_component_register(
    SRCS "live_client.c" "live_tts.c" "live_heap.c"
    INCLUDE_DIRS "include"
    REQUIRES live esp_common freertos
    PRIV_REQUIRES espressif__esp_websocket_client mbedtls esp_timer heap
)

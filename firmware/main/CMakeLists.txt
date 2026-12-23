idf_component_register(
    SRCS "main.c" "app.c" "alarm_store.c" "power_store.c" "weather_fetch.c" "lights_fetch.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_psram spi_flash display freertos live conversation audio mbedtls wakeword net live_client esp_timer esp_hw_support timers motion ambient head servo power esp_driver_gpio esp_adc nvs_flash weather lights esp_http_client
    # Системна інструкція живе в одному місці: її ж перевіряють скрипти в tools/llm-eval.
    EMBED_TXTFILES "${PROJECT_DIR}/../tools/llm-eval/system_prompt.md"
    # Заготовлені фрази (tools/phrases/generate.py).
    EMBED_FILES
        "${PROJECT_DIR}/assets/phrases/listen_1.pcm"
        "${PROJECT_DIR}/assets/phrases/listen_2.pcm"
        "${PROJECT_DIR}/assets/phrases/listen_3.pcm"
        "${PROJECT_DIR}/assets/phrases/heard_1.pcm"
        "${PROJECT_DIR}/assets/phrases/heard_2.pcm"
        "${PROJECT_DIR}/assets/phrases/heard_3.pcm"
        "${PROJECT_DIR}/assets/phrases/not_heard.pcm"
        "${PROJECT_DIR}/assets/phrases/no_connection.pcm"
        "${PROJECT_DIR}/assets/phrases/quota.pcm"
        "${PROJECT_DIR}/assets/phrases/timer_fallback.pcm"
        "${PROJECT_DIR}/assets/phrases/power_off.pcm"
        "${PROJECT_DIR}/assets/phrases/power_on.pcm"
)

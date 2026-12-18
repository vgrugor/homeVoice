idf_component_register(
    SRCS "main.c" "live_test.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_psram spi_flash display freertos live conversation audio mbedtls wakeword net live_client esp_timer
    # Системна інструкція живе в одному місці: її ж перевіряють скрипти в tools/llm-eval.
    EMBED_TXTFILES "${PROJECT_DIR}/../tools/llm-eval/system_prompt.md"
    # Заготовлені фрази, потрібні тестовим режимам (задачі 03 і 05); решту підключимо в задачі 08.
    EMBED_FILES
        "${PROJECT_DIR}/assets/phrases/listen_1.pcm"
        "${PROJECT_DIR}/assets/phrases/heard_1.pcm"
        "${PROJECT_DIR}/assets/phrases/not_heard.pcm"
        "${PROJECT_DIR}/assets/phrases/no_connection.pcm"
        "${PROJECT_DIR}/assets/phrases/quota.pcm"
)

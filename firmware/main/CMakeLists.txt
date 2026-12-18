idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_psram spi_flash display freertos live conversation audio mbedtls wakeword
    # Системна інструкція живе в одному місці: її ж перевіряють скрипти в tools/llm-eval.
    EMBED_TXTFILES "${PROJECT_DIR}/../tools/llm-eval/system_prompt.md"
    # Одна Заготовлена фраза для перевірки динаміка (задача 03); решту підключимо в задачі 08.
    EMBED_FILES "${PROJECT_DIR}/assets/phrases/listen_1.pcm"
)

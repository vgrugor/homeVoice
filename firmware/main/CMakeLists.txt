idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_psram spi_flash display freertos live conversation
    # Системна інструкція живе в одному місці: її ж перевіряють скрипти в tools/llm-eval.
    EMBED_TXTFILES "${PROJECT_DIR}/../tools/llm-eval/system_prompt.md"
)

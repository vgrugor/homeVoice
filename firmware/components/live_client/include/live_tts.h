#pragma once

// Озвучити текст голосом Alexa окремим коротким з'єднанням Gemini Live (Оголошення таймера).
// Працює поруч із відкритою Сесією: окреме з'єднання, без функцій, з інструкцією «прочитай
// дослівно». Блокує виклик до кінця, тож викликати з окремої задачі.

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *api_key;
    const char *model;
    const char *voice;
    const char *language;
    int max_ms;       // найдовший звук; довший обрізається
    int timeout_ms;   // на все озвучення
} live_tts_config_t;

// Озвучити text. *pcm — PCM 24 кГц моно 16 біт у PSRAM (звільнити free), *len — у байтах.
esp_err_t live_tts_say(const live_tts_config_t *cfg, const char *text, uint8_t **pcm, size_t *len);

#ifdef __cplusplus
}
#endif

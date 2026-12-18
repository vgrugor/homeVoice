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

// Шматок звуку, щойно надійшов (PCM 24 кГц моно 16 біт); дійсний лише під час виклику.
typedef void (*live_tts_audio_cb_t)(void *ctx, const uint8_t *pcm, size_t len);

typedef struct {
    const char *api_key;
    const char *model;
    const char *voice;
    const char *language;
    const char *system_prompt;   // NULL — «прочитай дослівно» (Оголошення таймера)
    int max_ms;       // найдовший звук; довший обрізається
    int timeout_ms;   // на все озвучення
    live_tts_audio_cb_t on_audio;  // якщо задано — звук іде сюди потоком, а не в *pcm
    void *ctx;
} live_tts_config_t;

// Озвучити text. Без on_audio: *pcm — PCM 24 кГц моно 16 біт у PSRAM (звільнити free),
// *len — у байтах. З on_audio: звук іде в нього, *pcm лишається NULL, *len — скільки байтів.
// Так само — відповідь моделі на текст (Жарт на рух): задати system_prompt.
esp_err_t live_tts_say(const live_tts_config_t *cfg, const char *text, uint8_t **pcm, size_t *len);

#ifdef __cplusplus
}
#endif

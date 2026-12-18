#pragma once

// Слово активації «Alexa» (ESP-SR WakeNet10).
//
// Поки ввімкнене, окрема задача забирає шматки з мікрофона (audio_mic_read) і шукає в них
// слово. Шматки, записані, поки грає динамік, пропускаються: пристрій не має реагувати на
// власний голос. Вимкнене Слово активації мікрофон не читає — тоді його читає хтось інший
// (передача звуку в Gemini Live).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Викликається з задачі Слова активації, коли почуто «Alexa». Має повертатися швидко.
typedef void (*wakeword_cb_t)(void *ctx);

// Завантажити модель із розділу model і запустити задачу (одразу ввімкнене).
esp_err_t wakeword_start(wakeword_cb_t on_wake, void *ctx);
void wakeword_set_enabled(bool enabled);
// Діагностика: прогнати готовий запис (16 кГц) крізь модель. Лише до wakeword_start.
// Повертає, скільки разів модель почула «Alexa».
int wakeword_detect_buffer(const int16_t *pcm, size_t samples);
// Поріг спрацювання (за замовчуванням DETECT_THRESHOLD у wakeword.c; нижчий — чутливіше).
void wakeword_set_threshold(float threshold);
bool wakeword_is_enabled(void);

#ifdef __cplusplus
}
#endif

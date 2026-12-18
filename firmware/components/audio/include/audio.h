#pragma once

// Звук пристрою: запис із мікрофона й відтворення на динамік.
//
// Мікрофон пише безперервно: шматки по 100 мс (AUDIO_MIC_CHUNK відліків, 16 кГц, моно, 16 біт)
// стають у чергу, звідки їх забирає audio_mic_read. Поки динамік грає (audio_is_playing),
// мікрофон чує сам пристрій, тож решта прошивки такі шматки ігнорує.
//
// Динамік грає PCM 24 кГц, моно, 16 біт із кільцевого буфера в PSRAM: відповідь можна
// докладати шматками, поки вона ще надходить. Гучність обмежена програмно (audio_set_volume).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_MIC_RATE 16000
#define AUDIO_MIC_CHUNK 1600   // 100 мс
#define AUDIO_SPK_RATE 24000

esp_err_t audio_init(void);

// Наступний шматок мікрофона (AUDIO_MIC_CHUNK відліків). false, якщо за timeout шматка не було.
bool audio_mic_read(int16_t *out, TickType_t timeout);
// Викинути все, що мікрофон накопичив у черзі.
void audio_mic_flush(void);

// Додати PCM 24 кГц (bytes байтів, вирівнювання не потрібне) у чергу динаміка.
// Можна викликати з кількох задач: шматки різних задач не перемішуються.
// Повертає, скільки байтів увійшло за timeout.
size_t audio_play(const void *pcm, size_t bytes, TickType_t timeout);
// Чекати, поки черга динаміка спорожніє і звук дограє. false, якщо не встигло за timeout.
bool audio_play_wait(TickType_t timeout);
// Динамік зараз грає (або щойно дограв і звук ще в DMA).
bool audio_is_playing(void);

// Гучність динаміка, 0–100 % (за замовчуванням AUDIO_DEFAULT_VOLUME).
// Динамік 8 Ом 0,5 Вт; MAX98357A від 5 В з GAIN напряму на VIN (6 дБ) на повній шкалі
// синуса дає ~2,5 В RMS, тобто ~0,8 Вт на 8 Ом. Потужність росте як квадрат гучності, тож
// при 80 % синус повної шкали — ~0,5 Вт. Мова в середньому на ~15 дБ тихіша за синус повної
// шкали, тому для голосу це великий запас. Вище AUDIO_MAX_VOLUME гучність не піднімається.
#define AUDIO_DEFAULT_VOLUME 70
#define AUDIO_MAX_VOLUME 80
void audio_set_volume(int percent);
int audio_get_volume(void);

#ifdef __cplusplus
}
#endif

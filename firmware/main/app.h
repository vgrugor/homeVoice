#pragma once

// Асистент: машина станів Звернення й Сесії (components/conversation), під'єднана до заліза.

#include <stddef.h>

#include "live_client.h"

typedef struct {
    const void *pcm;
    size_t len;
} pcm_clip_t;

// Заготовлені фрази. Для «Слухаю» і «Почула» — по кілька варіантів, програвач обирає випадково.
typedef struct {
    pcm_clip_t listen[3], heard[3];
    pcm_clip_t not_heard, no_connection, quota;
    pcm_clip_t timer_fallback;   // «Пора, роби!» — Оголошення таймера немає
    pcm_clip_t power_off, power_on;  // Повідомлення про Мережу, коли Gemini недоступний
} app_phrases_t;

// Запустити асистента (задачі працюють далі самі). У client заповнено все, крім on_event,
// on_closed і ctx.
void app_run(const app_phrases_t *phrases, const live_client_config_t *client);

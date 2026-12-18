#pragma once

// Тестовий режим задачі 05: на «Alexa» — одне Звернення через Gemini Live без машини станів.

#include <stddef.h>

#include "live_client.h"

typedef struct {
    const void *pcm;
    size_t len;
} pcm_clip_t;

typedef struct {
    pcm_clip_t listen, heard, not_heard, no_connection, quota;
} live_test_phrases_t;

// Запускає нескінченний цикл: чекає «Alexa», проводить Звернення, повертається до очікування.
// У client заповнено все, крім on_event, on_closed і ctx — їх ставить тестовий режим.
void live_test_run(const live_test_phrases_t *phrases, const live_client_config_t *client);

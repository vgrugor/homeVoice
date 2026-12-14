// Машина станів Звернення й Сесії. Програвач — це черга: фрази й звук Відповіді
// грають по черзі, а CONV_EV_PLAYBACK_DONE означає, що черга спорожніла.
#include "conversation.h"

#include <string.h>

// ---------------------------------------------------------------- дії

static void act(conv_t *c, conv_action_t a)
{
    c->cfg.on_action(c->cfg.ctx, &a);
}

static void show_idle(conv_t *c) { act(c, (conv_action_t){.type = CONV_ACT_SHOW_IDLE}); }
static void show_phase(conv_t *c, conv_phase_t p) { act(c, (conv_action_t){.type = CONV_ACT_SHOW_PHASE, .phase = p}); }
static void wake_word(conv_t *c, bool on) { act(c, (conv_action_t){.type = CONV_ACT_WAKE_WORD, .on = on}); }
static void mic(conv_t *c, bool on) { act(c, (conv_action_t){.type = CONV_ACT_MIC_STREAM, .on = on}); }

static void play_phrase(conv_t *c, conv_phrase_t p)
{
    c->playing = true;
    act(c, (conv_action_t){.type = CONV_ACT_PLAY_PHRASE, .phrase = p});
}

static void play_audio(conv_t *c, const uint8_t *pcm, size_t len)
{
    c->playing = true;
    act(c, (conv_action_t){.type = CONV_ACT_PLAY_AUDIO, .audio = {pcm, len}});
}

static void open_session(conv_t *c, uint32_t now)
{
    c->connecting = true;
    c->deadline = now + CONV_CONNECT_MS;
    act(c, (conv_action_t){.type = CONV_ACT_CONNECT,
                           .model = c->model == 0 ? c->cfg.primary_model : c->cfg.fallback_model});
}

static void close_session(conv_t *c)
{
    c->connected = false;
    c->connecting = false;
    c->model = 0;
    c->session_deadline = 0;
    act(c, (conv_action_t){.type = CONV_ACT_DISCONNECT});
}

// ---------------------------------------------------------------- переходи

void conv_init(conv_t *c, const conv_config_t *cfg)
{
    memset(c, 0, sizeof *c);
    c->cfg = *cfg;
    c->state = CONV_IDLE;
}

// Кінець Звернення (успішний чи ні): спокій, Слово активації знову слухаємо,
// а відкрита Сесія чекає наступного Звернення.
static void go_idle(conv_t *c, uint32_t now)
{
    c->state = CONV_IDLE;
    c->deadline = 0;
    c->utterance_deadline = 0;
    if (c->connected) {
        c->session_deadline = now + CONV_SESSION_IDLE_MS;
    }
    wake_word(c, true);
}

static void fail(conv_t *c, conv_phrase_t phrase, bool drop_connection)
{
    if (c->state == CONV_LISTENING) {
        mic(c, false);
    }
    if (drop_connection && (c->connected || c->connecting)) {
        close_session(c);
    }
    c->state = CONV_ERROR_CUE;
    c->deadline = 0;
    c->utterance_deadline = 0;
    play_phrase(c, phrase);
    show_idle(c);
}

static void start_listening(conv_t *c, uint32_t now)
{
    c->state = CONV_LISTENING;
    c->speech_started = false;
    c->deadline = now + CONV_NO_SPEECH_MS;
    c->utterance_deadline = now + CONV_MAX_UTTERANCE_MS;
    mic(c, true);
}

static void maybe_start_listening(conv_t *c, uint32_t now)
{
    if (c->state == CONV_CUE_LISTEN && c->cue_done && c->connected) {
        start_listening(c, now);
    }
}

static void start_reply(conv_t *c, uint32_t now, bool tell_server)
{
    mic(c, false);
    if (tell_server) {
        act(c, (conv_action_t){.type = CONV_ACT_END_AUDIO_STREAM});
    }
    c->state = CONV_REPLYING;
    c->audio_started = false;
    c->reply_done = false;
    c->deadline = now + CONV_REPLY_STALL_MS;
    c->utterance_deadline = 0;
    play_phrase(c, CONV_PHRASE_HEARD);
    show_phase(c, CONV_PHASE_THINKING);
}

static void maybe_finish_reply(conv_t *c, uint32_t now)
{
    if (c->state == CONV_REPLYING && c->reply_done && !c->playing) {
        show_idle(c);
        go_idle(c, now);
    }
}

static void on_wake_word(conv_t *c, uint32_t now)
{
    if (c->state != CONV_IDLE) {
        return;   // мікрофон зайнятий Зверненням або грає динамік
    }
    c->state = CONV_CUE_LISTEN;
    c->cue_done = false;
    c->session_deadline = 0;
    c->deadline = 0;
    wake_word(c, false);
    show_phase(c, CONV_PHASE_LISTENING);
    play_phrase(c, CONV_PHRASE_LISTEN);
    if (!c->connected && !c->connecting) {
        c->model = 0;
        open_session(c, now);
    }
}

static void on_closed(conv_t *c, live_close_t why, uint32_t now)
{
    bool was_open = c->connected || c->connecting;
    c->connected = false;
    c->connecting = false;
    c->session_deadline = 0;
    if (!was_open) {
        return;   // ми вже закрили його самі
    }

    switch (c->state) {
    case CONV_IDLE:
    case CONV_ERROR_CUE:
        c->model = 0;
        return;

    case CONV_CUE_LISTEN:
    case CONV_LISTENING:
        // Людина ще нічого не сказала — можна тихо перейти на резервну модель.
        if (why == LIVE_CLOSE_OVERLOADED && c->model == 0 && !c->speech_started) {
            if (c->state == CONV_LISTENING) {
                mic(c, false);
                c->state = CONV_CUE_LISTEN;
                c->cue_done = true;
                c->utterance_deadline = 0;
            }
            c->model = 1;
            open_session(c, now);
            return;
        }
        break;

    case CONV_REPLYING:
        break;
    }
    c->model = 0;
    fail(c, why == LIVE_CLOSE_QUOTA ? CONV_PHRASE_QUOTA : CONV_PHRASE_NO_CONNECTION, false);
}

void conv_handle(conv_t *c, const conv_event_t *e, uint32_t now)
{
    switch (e->type) {
    case CONV_EV_WAKE_WORD:
        on_wake_word(c, now);
        break;

    case CONV_EV_PLAYBACK_DONE:
        c->playing = false;
        if (c->state == CONV_CUE_LISTEN) {
            c->cue_done = true;
            maybe_start_listening(c, now);
        } else if (c->state == CONV_REPLYING) {
            maybe_finish_reply(c, now);
        } else if (c->state == CONV_ERROR_CUE) {
            go_idle(c, now);
        }
        break;

    case CONV_EV_LIVE_READY:
        if (!c->connecting) {
            break;   // запізніле «готово» після того, як ми здалися
        }
        c->connecting = false;
        c->connected = true;
        if (c->state == CONV_CUE_LISTEN) {
            c->deadline = 0;
            maybe_start_listening(c, now);
        }
        break;

    case CONV_EV_SPEECH_STARTED:
        if (c->state == CONV_LISTENING) {
            c->speech_started = true;
            c->deadline = 0;   // далі обмежує лише найдовше Звернення
        }
        break;

    case CONV_EV_SPEECH_ENDED:
        if (c->state == CONV_LISTENING) {
            start_reply(c, now, false);
        }
        break;

    case CONV_EV_AUDIO:
        if (c->state != CONV_REPLYING || c->reply_done) {
            break;   // після помилки чи кінця Відповіді запізнілий звук не грає
        }
        if (!c->audio_started) {
            c->audio_started = true;
            show_phase(c, CONV_PHASE_SPEAKING);
        }
        c->deadline = now + CONV_REPLY_STALL_MS;
        play_audio(c, e->audio.pcm, e->audio.len);
        break;

    case CONV_EV_REPLY_DONE:
        if (c->state == CONV_REPLYING) {
            c->reply_done = true;
            c->deadline = 0;
            maybe_finish_reply(c, now);
        }
        break;

    case CONV_EV_CLOSED:
        on_closed(c, e->close, now);
        break;
    }
}

// ---------------------------------------------------------------- час

static bool due(uint32_t deadline, uint32_t now)
{
    return deadline != 0 && (int32_t)(now - deadline) >= 0;
}

void conv_tick(conv_t *c, uint32_t now)
{
    switch (c->state) {
    case CONV_IDLE:
        if (due(c->session_deadline, now) && c->connected) {
            close_session(c);
        }
        break;

    case CONV_CUE_LISTEN:
        if (due(c->deadline, now)) {
            fail(c, CONV_PHRASE_NO_CONNECTION, true);
        }
        break;

    case CONV_LISTENING:
        if (due(c->deadline, now)) {
            fail(c, CONV_PHRASE_NOT_HEARD, false);
        } else if (due(c->utterance_deadline, now)) {
            start_reply(c, now, true);
        }
        break;

    case CONV_REPLYING:
        if (due(c->deadline, now)) {
            fail(c, CONV_PHRASE_NO_CONNECTION, true);
        }
        break;

    case CONV_ERROR_CUE:
        break;
    }
}

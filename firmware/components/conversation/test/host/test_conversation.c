// Сценарії машини станів. Кожна дія записується коротким словом, тож очікування
// читаються як послідовність: "phase:listening wake:off phrase:listen connect:main".
#include <stdio.h>
#include <string.h>

#include "conversation.h"

static int failures;
static int checks;
static char log_buf[2048];

static void on_action(void *ctx, const conv_action_t *a)
{
    (void)ctx;
    char w[64];
    static const char *phase[] = {"listening", "thinking", "speaking"};
    static const char *phrase[] = {"listen", "heard", "not_heard", "no_connection", "quota"};
    switch (a->type) {
    case CONV_ACT_SHOW_IDLE: snprintf(w, sizeof w, "idle"); break;
    case CONV_ACT_SHOW_PHASE: snprintf(w, sizeof w, "phase:%s", phase[a->phase]); break;
    case CONV_ACT_WAKE_WORD: snprintf(w, sizeof w, "wake:%s", a->on ? "on" : "off"); break;
    case CONV_ACT_PLAY_PHRASE: snprintf(w, sizeof w, "phrase:%s", phrase[a->phrase]); break;
    case CONV_ACT_PLAY_AUDIO: snprintf(w, sizeof w, "audio:%zu", a->audio.len); break;
    case CONV_ACT_MIC_STREAM: snprintf(w, sizeof w, "mic:%s", a->on ? "on" : "off"); break;
    case CONV_ACT_END_AUDIO_STREAM: snprintf(w, sizeof w, "end"); break;
    case CONV_ACT_CONNECT: snprintf(w, sizeof w, "connect:%s", a->model); break;
    case CONV_ACT_DISCONNECT: snprintf(w, sizeof w, "disconnect"); break;
    }
    if (log_buf[0]) {
        strncat(log_buf, " ", sizeof log_buf - strlen(log_buf) - 1);
    }
    strncat(log_buf, w, sizeof log_buf - strlen(log_buf) - 1);
}

static conv_t c;
static uint32_t now;

static void start(void)
{
    conv_config_t cfg = {"main", "backup", on_action, NULL};
    conv_init(&c, &cfg);
    now = 1000;
    log_buf[0] = 0;
}

// Подія, потім перевірка дій, які вона спричинила.
static void ev(conv_event_type_t t) { conv_event_t e = {.type = t}; conv_handle(&c, &e, now); }
static void closed(live_close_t why) { conv_event_t e = {.type = CONV_EV_CLOSED, .close = why}; conv_handle(&c, &e, now); }
static void audio(size_t len)
{
    static const uint8_t pcm[64];
    conv_event_t e = {.type = CONV_EV_AUDIO, .audio = {pcm, len}};
    conv_handle(&c, &e, now);
}
static void wait_ms(uint32_t ms) { now += ms; conv_tick(&c, now); }

#define EXPECT(want)                                                              \
    do {                                                                          \
        checks++;                                                                 \
        if (strcmp(log_buf, want) != 0) {                                         \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d\n    чекали: «%s»\n    маємо:  «%s»\n",      \
                   __FILE__, __LINE__, want, log_buf);                            \
        }                                                                         \
        log_buf[0] = 0;                                                           \
    } while (0)

#define EXPECT_STATE(s)                                                           \
    do {                                                                          \
        checks++;                                                                 \
        if (c.state != (s)) {                                                     \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d: стан %d, а чекали %d\n", __FILE__, __LINE__, \
                   c.state, s);                                                   \
        }                                                                         \
    } while (0)

// Звернення від Слова активації до готового звуку на сервер, з новим з'єднанням.
static void reach_listening(void)
{
    ev(CONV_EV_WAKE_WORD);
    EXPECT("wake:off phase:listening phrase:listen connect:main");
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("");
    ev(CONV_EV_LIVE_READY);
    EXPECT("mic:on");
    EXPECT_STATE(CONV_LISTENING);
}

static void finish_reply(void)
{
    ev(CONV_EV_SPEECH_STARTED);
    ev(CONV_EV_SPEECH_ENDED);
    EXPECT("mic:off phrase:heard phase:thinking");
    ev(CONV_EV_PLAYBACK_DONE);
    audio(10);
    EXPECT("phase:speaking audio:10");
    ev(CONV_EV_REPLY_DONE);
    EXPECT("");
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("idle wake:on");
    EXPECT_STATE(CONV_IDLE);
}

// ---------------------------------------------------------------- сценарії

static void happy_path(void)
{
    printf("звичайне Звернення\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    EXPECT("");
    ev(CONV_EV_SPEECH_ENDED);
    EXPECT("mic:off phrase:heard phase:thinking");
    ev(CONV_EV_PLAYBACK_DONE);          // «Почула» відзвучало, відповіді ще нема
    EXPECT("");
    audio(10);
    EXPECT("phase:speaking audio:10");
    audio(20);
    EXPECT("audio:20");
    ev(CONV_EV_PLAYBACK_DONE);          // програвач з'їв усе, а сервер ще шле: не кінець
    EXPECT("");
    audio(30);
    EXPECT("audio:30");
    ev(CONV_EV_REPLY_DONE);
    EXPECT("");                         // ще грає
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("idle wake:on");
    EXPECT_STATE(CONV_IDLE);
}

static void ready_before_cue_ends(void)
{
    printf("з'єднання готове раніше, ніж відзвучало «Слухаю»\n");
    start();
    ev(CONV_EV_WAKE_WORD);
    EXPECT("wake:off phase:listening phrase:listen connect:main");
    ev(CONV_EV_LIVE_READY);
    EXPECT("");                         // мікрофон не вмикаємо, поки грає динамік
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("mic:on");
}

static void session_reuse_and_idle_close(void)
{
    printf("Сесія: друге Звернення в тому самому з'єднанні, закриття після тиші\n");
    start();
    reach_listening();
    finish_reply();
    wait_ms(60000);
    ev(CONV_EV_WAKE_WORD);
    EXPECT("wake:off phase:listening phrase:listen");   // без connect
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("mic:on");
    finish_reply();
    wait_ms(CONV_SESSION_IDLE_MS - 1);
    EXPECT("");
    wait_ms(1);
    EXPECT("disconnect");
    ev(CONV_EV_WAKE_WORD);
    EXPECT("wake:off phase:listening phrase:listen connect:main");
}

static void reply_without_audio(void)
{
    printf("Відповідь без звуку\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    ev(CONV_EV_SPEECH_ENDED);
    EXPECT("mic:off phrase:heard phase:thinking");
    ev(CONV_EV_PLAYBACK_DONE);
    ev(CONV_EV_REPLY_DONE);
    EXPECT("idle wake:on");
}

static void silence_after_cue(void)
{
    printf("тиша після «Слухаю»\n");
    start();
    reach_listening();
    wait_ms(CONV_NO_SPEECH_MS - 1);
    EXPECT("");
    wait_ms(1);
    EXPECT("mic:off phrase:not_heard idle");
    EXPECT_STATE(CONV_ERROR_CUE);
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("wake:on");
    EXPECT_STATE(CONV_IDLE);
    ev(CONV_EV_WAKE_WORD);              // з'єднання лишилось
    EXPECT("wake:off phase:listening phrase:listen");
}

static void speech_started_cancels_silence_timeout(void)
{
    printf("мовлення почалось — тиша вже не скасовує Звернення\n");
    start();
    reach_listening();
    wait_ms(3000);
    ev(CONV_EV_SPEECH_STARTED);
    wait_ms(4000);
    EXPECT("");
}

static void utterance_too_long(void)
{
    printf("Звернення довше 15 с\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    wait_ms(CONV_MAX_UTTERANCE_MS - 1);
    EXPECT("");
    wait_ms(1);
    EXPECT("mic:off end phrase:heard phase:thinking");
    EXPECT_STATE(CONV_REPLYING);
}

static void wake_word_ignored_while_busy(void)
{
    printf("Слово активації посеред Звернення\n");
    start();
    reach_listening();
    ev(CONV_EV_WAKE_WORD);
    EXPECT("");
    EXPECT_STATE(CONV_LISTENING);
}

static void overloaded_then_fallback(void)
{
    printf("основна модель перевантажена → резервна\n");
    start();
    ev(CONV_EV_WAKE_WORD);
    EXPECT("wake:off phase:listening phrase:listen connect:main");
    closed(LIVE_CLOSE_OVERLOADED);
    EXPECT("connect:backup");
    ev(CONV_EV_PLAYBACK_DONE);
    ev(CONV_EV_LIVE_READY);
    EXPECT("mic:on");
    finish_reply();
    // Наступна Сесія знову починається з основної моделі.
    wait_ms(CONV_SESSION_IDLE_MS);
    EXPECT("disconnect");
    ev(CONV_EV_WAKE_WORD);
    EXPECT("wake:off phase:listening phrase:listen connect:main");
}

static void both_models_overloaded(void)
{
    printf("обидві моделі перевантажені\n");
    start();
    ev(CONV_EV_WAKE_WORD);
    closed(LIVE_CLOSE_OVERLOADED);
    EXPECT("wake:off phase:listening phrase:listen connect:main connect:backup");
    closed(LIVE_CLOSE_OVERLOADED);
    EXPECT("phrase:no_connection idle");
    ev(CONV_EV_PLAYBACK_DONE);          // черга з «Слухаю» і «Немає зв'язку» спорожніла
    EXPECT("wake:on");
}

static void overloaded_while_listening_before_speech(void)
{
    printf("перевантаження, коли звук уже йде, але мовлення ще не почалось\n");
    start();
    reach_listening();
    closed(LIVE_CLOSE_OVERLOADED);
    EXPECT("mic:off connect:backup");
    ev(CONV_EV_LIVE_READY);
    EXPECT("mic:on");
}

static void overloaded_after_speech(void)
{
    printf("перевантаження, коли людина вже говорила\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    closed(LIVE_CLOSE_OVERLOADED);
    EXPECT("mic:off phrase:no_connection idle");
}

static void quota_during_reply(void)
{
    printf("квота вичерпалась посеред Відповіді\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    ev(CONV_EV_SPEECH_ENDED);
    ev(CONV_EV_PLAYBACK_DONE);
    audio(10);
    EXPECT("mic:off phrase:heard phase:thinking phase:speaking audio:10");
    closed(LIVE_CLOSE_QUOTA);
    EXPECT("phrase:quota idle");
    audio(10);                           // запізнілий звук уже не грає
    ev(CONV_EV_REPLY_DONE);
    EXPECT("");
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("wake:on");
    ev(CONV_EV_WAKE_WORD);               // з'єднання закрите — відкриваємо нове
    EXPECT("wake:off phase:listening phrase:listen connect:main");
}

static void dropped_mid_reply(void)
{
    printf("обрив посеред Відповіді\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    ev(CONV_EV_SPEECH_ENDED);
    audio(10);
    EXPECT("mic:off phrase:heard phase:thinking phase:speaking audio:10");
    closed(LIVE_CLOSE_OTHER);
    EXPECT("phrase:no_connection idle");
}

static void connect_timeout(void)
{
    printf("з'єднання не встановилось за 10 с\n");
    start();
    ev(CONV_EV_WAKE_WORD);
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("wake:off phase:listening phrase:listen connect:main");
    wait_ms(CONV_CONNECT_MS - 1);
    EXPECT("");
    wait_ms(1);
    EXPECT("disconnect phrase:no_connection idle");
    ev(CONV_EV_LIVE_READY);              // запізніле «готово» нічого не вмикає
    EXPECT("");
}

static void reply_stalls(void)
{
    printf("сервер замовк після «Почула»\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    ev(CONV_EV_SPEECH_ENDED);
    ev(CONV_EV_PLAYBACK_DONE);
    EXPECT("mic:off phrase:heard phase:thinking");
    wait_ms(CONV_REPLY_STALL_MS - 1);
    EXPECT("");
    wait_ms(1);
    EXPECT("disconnect phrase:no_connection idle");
}

static void audio_resets_stall_timer(void)
{
    printf("кожен шматок звуку відсуває таймаут\n");
    start();
    reach_listening();
    ev(CONV_EV_SPEECH_STARTED);
    ev(CONV_EV_SPEECH_ENDED);
    EXPECT("mic:off phrase:heard phase:thinking");
    wait_ms(CONV_REPLY_STALL_MS - 100);
    audio(5);
    EXPECT("phase:speaking audio:5");
    wait_ms(CONV_REPLY_STALL_MS - 100);
    EXPECT("");
}

static void server_closes_idle_session(void)
{
    printf("сервер сам закрив Сесію у спокої\n");
    start();
    reach_listening();
    finish_reply();
    closed(LIVE_CLOSE_AUTH);             // 1008 через бездіяльність
    EXPECT("");
    wait_ms(CONV_SESSION_IDLE_MS);       // і ми вже не закриваємо вдруге
    EXPECT("");
    ev(CONV_EV_WAKE_WORD);
    EXPECT("wake:off phase:listening phrase:listen connect:main");
}

int main(void)
{
    happy_path();
    ready_before_cue_ends();
    session_reuse_and_idle_close();
    reply_without_audio();
    silence_after_cue();
    speech_started_cancels_silence_timeout();
    utterance_too_long();
    wake_word_ignored_while_busy();
    overloaded_then_fallback();
    both_models_overloaded();
    overloaded_while_listening_before_speech();
    overloaded_after_speech();
    quota_during_reply();
    dropped_mid_reply();
    connect_timeout();
    reply_stalls();
    audio_resets_stall_timer();
    server_closes_idle_session();
    printf("\n%d перевірок, %d не пройшло\n", checks, failures);
    return failures ? 1 : 0;
}

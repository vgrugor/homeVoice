// Тести ядра Gemini Live. Головні — програвання справжніх сесій з test/fixtures,
// записаних tools/llm-eval/record_live.py.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "live_core.h"

static int failures;
static int checks;

#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            printf("  НЕ ПРОЙШЛО %s:%d: %s — ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__);                                           \
            printf("\n");                                                  \
        }                                                                  \
    } while (0)

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = malloc((size_t)n + 1);
    size_t got = fread(s, 1, (size_t)n, f);
    s[got] = 0;
    fclose(f);
    return s;
}

// ---------------------------------------------------------------- запис подій

#define MAX_EVENTS 256

typedef struct {
    live_event_type_t type;
    char id[64];
    char name[32];
    char args[256];
    bool silent;
    bool respond;
    bool last;
    size_t audio_len;
} recorded_t;

typedef struct {
    recorded_t ev[MAX_EVENTS];
    int n;
} recorder_t;

static void record(void *ctx, const live_event_t *e)
{
    recorder_t *r = ctx;
    if (r->n >= MAX_EVENTS) {
        return;
    }
    recorded_t *x = &r->ev[r->n++];
    memset(x, 0, sizeof *x);
    x->type = e->type;
    if (e->type == LIVE_EV_TOOL_CALL) {
        snprintf(x->id, sizeof x->id, "%s", e->tool_call.id);
        snprintf(x->name, sizeof x->name, "%s", e->tool_call.name);
        snprintf(x->args, sizeof x->args, "%s", e->tool_call.args_json);
        x->silent = e->tool_call.silent;
        x->respond = e->tool_call.respond;
        x->last = e->tool_call.last;
    } else if (e->type == LIVE_EV_AUDIO) {
        x->audio_len = e->audio.len;
    }
}

static int count(const recorder_t *r, live_event_type_t t)
{
    int c = 0;
    for (int i = 0; i < r->n; i++) {
        c += r->ev[i].type == t;
    }
    return c;
}

static int first(const recorder_t *r, live_event_type_t t)
{
    for (int i = 0; i < r->n; i++) {
        if (r->ev[i].type == t) {
            return i;
        }
    }
    return -1;
}

// ---------------------------------------------------------------- base64

static void test_base64(void)
{
    printf("base64\n");
    const char *plain[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
    const char *coded[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=", "Zm9vYmFy"};
    for (int i = 0; i < 7; i++) {
        char out[16] = {0};
        size_t n = live_base64_encode(out, (const uint8_t *)plain[i], strlen(plain[i]));
        CHECK(n == strlen(coded[i]) && strcmp(out, coded[i]) == 0, "«%s» → «%s»", plain[i], out);
        CHECK(live_base64_encoded_size(strlen(plain[i])) == strlen(coded[i]), "розмір для «%s»", plain[i]);
        uint8_t back[16] = {0};
        size_t m = live_base64_decode(back, coded[i], strlen(coded[i]));
        CHECK(m == strlen(plain[i]) && memcmp(back, plain[i], m) == 0, "назад «%s»", coded[i]);
    }
    uint8_t junk[8];
    CHECK(live_base64_decode(junk, "Zm9*", 4) == (size_t)-1, "недопустимий символ");
    CHECK(live_base64_decode(junk, "Zm9", 3) == (size_t)-1, "довжина не кратна 4");
}

// ---------------------------------------------------------------- повідомлення клієнта

static void test_build_audio(void)
{
    printf("звук з мікрофона\n");
    const uint8_t pcm[] = {1, 2, 3};
    char out[128];
    size_t n = live_build_audio(out, sizeof out, pcm, sizeof pcm);
    const char *want = "{\"realtimeInput\":{\"audio\":{\"data\":\"AQID\",\"mimeType\":\"audio/pcm;rate=16000\"}}}";
    CHECK(n == strlen(want) && strcmp(out, want) == 0, "%s", out);
    CHECK(live_audio_message_size(sizeof pcm) == strlen(want) + 1, "розмір %zu", live_audio_message_size(sizeof pcm));
    CHECK(live_build_audio(out, strlen(want), pcm, sizeof pcm) == 0, "замалий буфер");

    // 100 мс звуку — стільки плата шле за раз.
    static uint8_t chunk[3200];
    static char big[8192];
    n = live_build_audio(big, sizeof big, chunk, sizeof chunk);
    CHECK(n > 0 && n + 1 <= live_audio_message_size(sizeof chunk), "100 мс → %zu байтів", n);
}

static void test_tool_response(void)
{
    printf("відповідь на виклик функції\n");
    char *s = live_build_tool_response("call_1", "show_text", "{\"ok\":true}", false);
    cJSON *got = cJSON_Parse(s);
    cJSON *want = cJSON_Parse("{\"toolResponse\":{\"functionResponses\":[{\"id\":\"call_1\",\"name\":\"show_text\","
                              "\"response\":{\"ok\":true}}]}}");
    CHECK(got && cJSON_Compare(got, want, true), "%s", s ? s : "NULL");
    cJSON_Delete(got);
    cJSON_Delete(want);
    free(s);
    CHECK(live_build_tool_response("call_1", "show_text", "не json", false) == NULL, "поганий result_json");

    // Кілька відповідей одним повідомленням, у порядку викликів.
    live_tool_result_t two[] = {
        {"c1", "show_text", "{\"result\":\"ok\"}", true},
        {"c2", "show_emotion", "{\"result\":\"ok\",\"scheduling\":\"WHEN_IDLE\"}", true},
    };
    char *g = live_build_tool_responses(two, 2);
    const char *want_g = "{\"toolResponse\":{\"functionResponses\":["
                         "{\"id\":\"c1\",\"name\":\"show_text\",\"response\":{\"result\":\"ok\",\"scheduling\":\"SILENT\"}},"
                         "{\"id\":\"c2\",\"name\":\"show_emotion\",\"response\":{\"result\":\"ok\",\"scheduling\":\"SILENT\"}}]}}";
    CHECK(g && strcmp(g, want_g) == 0, "дві відповіді разом: %s", g ? g : "NULL");
    free(g);
    CHECK(live_build_tool_responses(two, 0) == NULL, "порожня група");
    CHECK(live_build_tool_responses(NULL, 1) == NULL, "NULL");
    live_tool_result_t bad[] = {{"c1", "show_text", "{}", true}, {"c2", "set_timer", "[1]", false}};
    CHECK(live_build_tool_responses(bad, 2) == NULL, "другий result_json не об'єкт");

    // Неблокувальна функція: scheduling SILENT поруч із результатом.
    s = live_build_tool_response("call_2", "show_emotion", "{\"result\":\"ok\"}", true);
    got = cJSON_Parse(s);
    want = cJSON_Parse("{\"toolResponse\":{\"functionResponses\":[{\"id\":\"call_2\",\"name\":\"show_emotion\","
                       "\"response\":{\"result\":\"ok\",\"scheduling\":\"SILENT\"}}]}}");
    CHECK(got && cJSON_Compare(got, want, true), "silent: %s", s ? s : "NULL");
    cJSON_Delete(got);
    cJSON_Delete(want);
    free(s);
}

// ---------------------------------------------------------------- закриття

static void test_close(void)
{
    printf("закриття з'єднання\n");
    CHECK(live_classify_close(1000, "") == LIVE_CLOSE_NORMAL, "1000");
    CHECK(live_classify_close(1011, "This model is currently experiencing high demand. Spikes in demand are "
                                    "usually temporary. Please try again later.") == LIVE_CLOSE_OVERLOADED,
          "перевантаження, як прийшло 14.12.2026");
    CHECK(live_classify_close(1011, "You exceeded your current quota, please check your plan and billing "
                                    "details.") == LIVE_CLOSE_QUOTA, "квота");
    CHECK(live_classify_close(1008, "API key not valid") == LIVE_CLOSE_AUTH, "1008");
    CHECK(live_classify_close(1011, "Internal error encountered.") == LIVE_CLOSE_OTHER, "інша 1011");
    CHECK(live_classify_close(1006, NULL) == LIVE_CLOSE_OTHER, "обрив без причини");
}

// ---------------------------------------------------------------- події з синтетичних повідомлень

static void feed(live_core_t *c, const char *json)
{
    live_core_handle_message(c, json, strlen(json));
}

static const char SYNTH_DECLARATIONS[] =
    "[{\"name\":\"show_emotion\",\"behavior\":\"NON_BLOCKING\"},"
    "{\"name\":\"show_text\",\"behavior\":\"NON_BLOCKING\"},"
    "{\"name\":\"set_timer\",\"behavior\":\"BLOCKING\"},{\"name\":\"list_timers\"}]";

static void test_synthetic(void)
{
    printf("окремі повідомлення сервера\n");
    static recorder_t r;
    memset(&r, 0, sizeof r);
    live_core_t c;
    live_core_init(&c, SYNTH_DECLARATIONS, record, &r);

    CHECK(c.silent_count == 2, "неблокувальних функцій %d", c.silent_count);
    CHECK(live_core_handle_message(&c, "{не json", 8) == LIVE_ERR_JSON, "поганий JSON");
    feed(&c, "{}");
    feed(&c, "{\"sessionResumptionUpdate\":{\"newHandle\":\"x\",\"resumable\":true}}");
    CHECK(r.n == 0, "порожні й невідомі повідомлення без подій, а маємо %d", r.n);

    feed(&c, "{\"setupComplete\":{}}");
    CHECK(r.n == 1 && r.ev[0].type == LIVE_EV_SETUP_DONE, "setupComplete");

    // Хід із викликом функції: його turnComplete не завершує Відповідь.
    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"show_emotion\",\"args\":{\"name\":\"happy\"},\"id\":\"c1\"}]}}");
    feed(&c, "{\"serverContent\":{\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 0, "хід із викликом функції не кінець Відповіді");
    CHECK(r.n == 1 && strcmp(r.ev[0].args, "{\"name\":\"happy\"}") == 0, "аргументи: %s", r.ev[0].args);

    // Наступний хід зі звуком — уже Відповідь.
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"mimeType\":\"audio/pcm;rate=24000\","
             "\"data\":\"AQIDBA==\"}}]},\"outputTranscription\":{\"text\":\"Привіт\"}}}");
    feed(&c, "{\"serverContent\":{\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 1 && r.ev[r.n - 1].type == LIVE_EV_REPLY_DONE, "кінець Відповіді");
    int a = first(&r, LIVE_EV_AUDIO);
    CHECK(a >= 0 && r.ev[a].audio_len == 4, "звук 4 байти");
    CHECK(count(&r, LIVE_EV_SAID_TEXT) == 1, "транскрипція відповіді");

    // Відповідь без звуку й без функцій теж закінчується.
    r.n = 0;
    feed(&c, "{\"serverContent\":{\"turnComplete\":true}}");
    CHECK(r.n == 1 && r.ev[0].type == LIVE_EV_REPLY_DONE, "порожня Відповідь");

    // Виклик функції, а потім мова в тому самому ході: цей хід — уже Відповідь,
    // інакше пристрій чекав би наступного ходу й лишився б у Стані «говорю».
    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"show_text\",\"args\":{\"text\":\"391\"},\"id\":\"c2\"}]}}");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]}}}");
    feed(&c, "{\"serverContent\":{\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 1, "виклик і мова в одному ході");

    // Модель сказала відповідь, а вже потім викликала show_emotion (неблокувальну):
    // нового ходу не буде, тож цей turnComplete — кінець Відповіді. Раніше пристрій
    // чекав наступного ходу, а модель у ньому повторювала сказане.
    r.n = 0;
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]}}}");
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"show_emotion\",\"args\":{\"name\":\"happy\"},\"id\":\"c3\"}]}}");
    int t = first(&r, LIVE_EV_TOOL_CALL);
    CHECK(t >= 0 && r.ev[t].silent, "show_emotion позначено silent");
    feed(&c, "{\"serverContent\":{\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 1, "мова, потім неблокувальний виклик — кінець Відповіді");

    // Блокувальний виклик після мови: модель продовжить у наступному ході.
    r.n = 0;
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]}}}");
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"set_timer\",\"args\":{\"seconds\":60},\"id\":\"c4\"}]}}");
    t = first(&r, LIVE_EV_TOOL_CALL);
    CHECK(t >= 0 && !r.ev[t].silent, "set_timer не silent");
    feed(&c, "{\"serverContent\":{\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 0, "блокувальний виклик після мови — ще не кінець");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]},\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 1, "кінець після наступного ходу");

    // Нова Відповідь після тієї, що була зі звуком: неблокувальний виклик ще до мови
    // не завершує її — звук попереднього ходу не рахується.
    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"show_text\",\"args\":{\"text\":\"4\"},\"id\":\"c6\"}]}}");
    feed(&c, "{\"serverContent\":{\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 0, "неблокувальний виклик до мови в новому ході — ще не кінець");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]},\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 1, "кінець, коли прозвучала мова");

    // Функція без behavior вважається блокувальною.
    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"list_timers\",\"id\":\"c5\"}]}}");
    CHECK(r.n == 1 && !r.ev[0].silent, "list_timers не silent");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]},\"turnComplete\":true}}");

    // Кілька викликів в одному toolCall. Змішана група (блокувальний + неблокувальний): відповідати
    // лише на блокувальний — відповідь на неблокувальний поруч запускала ще один хід, і модель
    // повторювала всю Відповідь (перевірено 19.12.2026, 3 з 3). Лише неблокувальні: відповідати на
    // всі, інакше модель мовчить. Останній виклик групи позначено last.
    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"show_emotion\",\"args\":{\"name\":\"happy\"},\"id\":\"g1\"},"
             "{\"name\":\"set_timer\",\"args\":{\"seconds\":15},\"id\":\"g2\"}]}}");
    CHECK(r.n == 2 && r.ev[0].silent && !r.ev[0].respond && !r.ev[0].last, "змішана: show_emotion без відповіді");
    CHECK(r.n == 2 && !r.ev[1].silent && r.ev[1].respond && r.ev[1].last, "змішана: set_timer з відповіддю, останній");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]},\"turnComplete\":true}}");

    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"set_timer\",\"args\":{\"seconds\":15},\"id\":\"g3\"},"
             "{\"name\":\"show_emotion\",\"args\":{\"name\":\"happy\"},\"id\":\"g4\"}]}}");
    CHECK(r.n == 2 && r.ev[0].respond && !r.ev[0].last, "блокувальний першим: з відповіддю, не останній");
    CHECK(r.n == 2 && !r.ev[1].respond && r.ev[1].last, "неблокувальний останнім: без відповіді, але last");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]},\"turnComplete\":true}}");

    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"show_text\",\"args\":{\"text\":\"42\"},\"id\":\"g5\"},"
             "{\"name\":\"show_emotion\",\"args\":{\"name\":\"surprised\"},\"id\":\"g6\"}]}}");
    CHECK(r.n == 2 && r.ev[0].respond && r.ev[1].respond && r.ev[0].silent && r.ev[1].silent,
          "лише неблокувальні: відповідь на всі, silent");
    CHECK(r.n == 2 && !r.ev[0].last && r.ev[1].last, "лише неблокувальні: last на другому");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]},\"turnComplete\":true}}");

    // Виклик без id пропускається, тож last — на останньому справжньому.
    r.n = 0;
    feed(&c, "{\"toolCall\":{\"functionCalls\":[{\"name\":\"list_timers\",\"id\":\"g7\"},{\"name\":\"show_text\"}]}}");
    CHECK(r.n == 1 && r.ev[0].respond && r.ev[0].last, "без id: last на list_timers");
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"AQID\"}}]},\"turnComplete\":true}}");

    // Мовлення людини.
    r.n = 0;
    feed(&c, "{\"voiceActivity\":{\"type\":\"ACTIVITY_START\"}}");
    feed(&c, "{\"serverContent\":{\"inputTranscription\":{\"text\":\"Яка столиця?\"}}}");
    feed(&c, "{\"voiceActivity\":{\"type\":\"ACTIVITY_END\"}}");
    CHECK(r.n == 3 && r.ev[0].type == LIVE_EV_SPEECH_STARTED && r.ev[1].type == LIVE_EV_HEARD_TEXT &&
              r.ev[2].type == LIVE_EV_SPEECH_ENDED, "мовлення: %d подій", r.n);

    // Пошкоджений звук пропускається, решта повідомлення обробляється.
    r.n = 0;
    feed(&c, "{\"serverContent\":{\"modelTurn\":{\"parts\":[{\"inlineData\":{\"data\":\"***\"}}]},\"turnComplete\":true}}");
    CHECK(count(&r, LIVE_EV_AUDIO) == 0 && count(&r, LIVE_EV_REPLY_DONE) == 1, "пошкоджений звук");
}

// ---------------------------------------------------------------- записані сесії

static void test_fixture(const char *path, const char *declarations)
{
    printf("сесія %s\n", strrchr(path, '/') + 1);
    char *text = read_text(path);
    CHECK(text != NULL, "не читається %s", path);
    if (!text) {
        return;
    }
    static recorder_t r;
    memset(&r, 0, sizeof r);
    live_core_t c;
    live_core_init(&c, declarations, record, &r);
    int audio_parts = 0, calls_in_fixture = 0, responses_ok = 0, responses = 0;
    int group_start = 0;   // перша подія після останньої відповіді на виклики

    for (char *line = strtok(text, "\n"); line; line = strtok(NULL, "\n")) {
        cJSON *rec = cJSON_Parse(line);
        const char *dir = cJSON_GetStringValue(cJSON_GetObjectItem(rec, "dir"));
        cJSON *msg = cJSON_GetObjectItem(rec, "msg");

        if (strcmp(dir, "client") == 0 && cJSON_GetObjectItem(msg, "setup")) {
            // Те, що зібрала б плата, має збігатися з тим, що прийняв сервер.
            cJSON *s = cJSON_GetObjectItem(msg, "setup");
            const char *model = cJSON_GetStringValue(cJSON_GetObjectItem(s, "model")) + strlen("models/");
            live_setup_t cfg = {model, "Zephyr", "uk-UA", "<system_prompt.md>", declarations};
            char *built = live_build_setup(&cfg);
            cJSON *ours = cJSON_Parse(built);
            CHECK(ours && cJSON_Compare(ours, msg, true), "setup відрізняється:\n    наш:   %s", built);
            cJSON_Delete(ours);
            free(built);
        } else if (strcmp(dir, "client") == 0 && cJSON_GetObjectItem(msg, "toolResponse")) {
            // Плата відповідає одним повідомленням на виклики, позначені respond, з групи викликів,
            // що прийшли після попередньої відповіді. Зібране нами має збігатися з тим, що прийняв сервер.
            cJSON *fr = cJSON_GetObjectItem(cJSON_GetObjectItem(msg, "toolResponse"), "functionResponses");
            responses++;
            live_tool_result_t items[8];
            char *results[8] = {0};
            int n = 0;
            bool all_found = true;
            for (int i = group_start; i < r.n && n < 8; i++) {
                if (r.ev[i].type != LIVE_EV_TOOL_CALL || !r.ev[i].respond) {
                    continue;
                }
                cJSON *one = NULL, *it;
                cJSON_ArrayForEach(it, fr) {
                    if (strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(it, "id")), r.ev[i].id) == 0) {
                        one = it;
                    }
                }
                all_found &= one != NULL;
                results[n] = one ? cJSON_PrintUnformatted(cJSON_GetObjectItem(one, "response")) : NULL;
                items[n] = (live_tool_result_t){r.ev[i].id, r.ev[i].name, results[n] ? results[n] : "{}", r.ev[i].silent};
                n++;
            }
            char *built = all_found ? live_build_tool_responses(items, (size_t)n) : NULL;
            cJSON *ours = built ? cJSON_Parse(built) : NULL;
            bool same = ours && cJSON_Compare(ours, msg, true);
            CHECK(same, "відповідь на виклики відрізняється:\n    наш:   %s", built ? built : "NULL");
            responses_ok += same;
            cJSON_Delete(ours);
            free(built);
            for (int i = 0; i < n; i++) {
                free(results[i]);
            }
            group_start = r.n;
        } else if (strcmp(dir, "server") == 0) {
            cJSON *parts = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(msg, "serverContent"),
                                                                   "modelTurn"), "parts");
            audio_parts += cJSON_GetArraySize(parts);
            calls_in_fixture += cJSON_GetArraySize(
                cJSON_GetObjectItem(cJSON_GetObjectItem(msg, "toolCall"), "functionCalls"));
            char *raw = cJSON_PrintUnformatted(msg);
            CHECK(live_core_handle_message(&c, raw, strlen(raw)) == LIVE_OK, "розбір %s", raw);
            free(raw);
        }
        cJSON_Delete(rec);
    }

    CHECK(r.n > 0 && r.ev[0].type == LIVE_EV_SETUP_DONE, "перша подія — SETUP_DONE");
    CHECK(count(&r, LIVE_EV_SPEECH_ENDED) == 1, "кінець фрази рівно раз, а не %d", count(&r, LIVE_EV_SPEECH_ENDED));
    CHECK(count(&r, LIVE_EV_REPLY_DONE) == 1, "кінець Відповіді рівно раз, а не %d", count(&r, LIVE_EV_REPLY_DONE));
    CHECK(r.n > 0 && r.ev[r.n - 1].type == LIVE_EV_REPLY_DONE, "кінець Відповіді — остання подія");
    CHECK(count(&r, LIVE_EV_AUDIO) == audio_parts && audio_parts > 0, "шматків звуку %d з %d",
          count(&r, LIVE_EV_AUDIO), audio_parts);
    CHECK(first(&r, LIVE_EV_AUDIO) > first(&r, LIVE_EV_SPEECH_ENDED), "звук лише після кінця фрази");
    CHECK(count(&r, LIVE_EV_TOOL_CALL) == calls_in_fixture, "викликів %d з %d", count(&r, LIVE_EV_TOOL_CALL),
          calls_in_fixture);
    CHECK(responses_ok == responses, "відповідей на виклики збіглося %d з %d", responses_ok, responses);
    free(text);
}

int main(void)
{
    test_base64();
    test_build_audio();
    test_tool_response();
    test_close();
    test_synthetic();

    char *declarations = read_text(DECLARATIONS_PATH);
    DIR *d = opendir(FIXTURES_DIR);
    struct dirent *e;
    int sessions = 0;
    while (d && (e = readdir(d))) {
        if (strstr(e->d_name, ".jsonl")) {
            char path[1024];
            snprintf(path, sizeof path, "%s/%s", FIXTURES_DIR, e->d_name);
            test_fixture(path, declarations);
            sessions++;
        }
    }
    if (d) {
        closedir(d);
    }
    free(declarations);
    CHECK(sessions >= 5, "знайдено сесій: %d", sessions);

    printf("\n%d перевірок, %d не пройшло\n", checks, failures);
    return failures ? 1 : 0;
}

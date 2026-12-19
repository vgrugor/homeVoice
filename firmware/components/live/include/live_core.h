// Ядро протоколу Gemini Live (ADR-0002): збирає повідомлення клієнта й розбирає
// повідомлення сервера в події. Без мережі, заліза й FreeRTOS — лише cJSON,
// тож тести збирають його на комп'ютері (test/host).
//
// Один об'єкт live_core_t відповідає одному Live-з'єднанню, тобто одній Сесії.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------- події

typedef enum {
    LIVE_EV_SETUP_DONE,      // сервер прийняв setup; можна слати звук
    LIVE_EV_SPEECH_STARTED,  // сервер почув початок мовлення
    LIVE_EV_SPEECH_ENDED,    // сервер вирішив, що фраза скінчилась → «Почула»
    LIVE_EV_HEARD_TEXT,      // транскрипція того, що почула (для журналу)
    LIVE_EV_SAID_TEXT,       // транскрипція того, що каже (для журналу)
    LIVE_EV_AUDIO,           // шматок відповіді: PCM 24 кГц моно 16 біт
    LIVE_EV_TOOL_CALL,       // модель викликає функцію плати; відповісти live_build_tool_responses
    LIVE_EV_REPLY_DONE,      // Відповідь на Звернення завершена
} live_event_type_t;

typedef struct {
    live_event_type_t type;
    // Дані дійсні лише під час виклику on_event.
    union {
        struct { const char *text; } text;                       // HEARD_TEXT, SAID_TEXT
        struct { const uint8_t *pcm; size_t len; } audio;        // AUDIO
        struct {
            const char *id;
            const char *name;
            const char *args_json;  // аргументи одним рядком JSON, напр. {"seconds":600}
            // Неблокувальна функція (behavior NON_BLOCKING, лише екран): відповісти на неї
            // з silent = true, щоб модель не починала хід заново й не повторювала сказане.
            bool silent;
            // Чи надсилати відповідь на цей виклик. На всі виклики одного toolCall відповідають
            // одним повідомленням: якщо серед них є блокувальний, то лише на блокувальні, бо
            // відповідь на неблокувальний поруч із ним запускає ще один хід і модель повторює
            // всю Відповідь; якщо блокувальних немає — на всі (без відповіді модель мовчить).
            bool respond;
            // Останній виклик цього toolCall: після нього зібрані відповіді треба надіслати.
            bool last;
        } tool_call;                                             // TOOL_CALL
    };
} live_event_t;

typedef void (*live_event_cb_t)(void *ctx, const live_event_t *event);

// ---------------------------------------------------------------- сесія

#define LIVE_MAX_SILENT_FUNCTIONS 8
#define LIVE_MAX_FUNCTION_NAME 32

typedef struct {
    live_event_cb_t on_event;
    void *ctx;
    // Хід, що закінчився блокувальним викликом функції: його turnComplete ще не кінець
    // Відповіді, бо мова прийде в наступному ході.
    bool tool_turn;
    bool audio_in_turn;  // у поточному ході вже був звук
    char silent[LIVE_MAX_SILENT_FUNCTIONS][LIVE_MAX_FUNCTION_NAME];
    int silent_count;
} live_core_t;

// function_declarations_json — той самий JSON-масив, що й у live_setup_t: з нього ядро
// бере назви неблокувальних функцій. NULL — усі функції блокувальні.
void live_core_init(live_core_t *core, const char *function_declarations_json,
                    live_event_cb_t on_event, void *ctx);

typedef enum {
    LIVE_OK = 0,
    LIVE_ERR_JSON,     // повідомлення сервера — не JSON
    LIVE_ERR_NO_MEM,
} live_err_t;

// Розбирає одне текстове повідомлення сервера й викликає on_event для кожної події,
// у порядку, в якому їх треба обробити. Невідомі поля пропускаються.
live_err_t live_core_handle_message(live_core_t *core, const char *json, size_t len);

// ---------------------------------------------------------------- повідомлення клієнта

typedef struct {
    const char *model;               // напр. "gemini-3.8-live", без "models/"
    const char *voice;               // напр. "Zephyr"
    const char *language;            // напр. "uk-UA"
    const char *system_prompt;
    const char *function_declarations_json;  // JSON-масив functionDeclarations
} live_setup_t;

// Повідомлення setup. Рядок виділено malloc; звільнити free(). NULL, якщо не вистачило
// пам'яті або function_declarations_json не є JSON-масивом.
char *live_build_setup(const live_setup_t *setup);

// Шматок звуку з мікрофона (PCM 16 кГц моно 16 біт) у готовий JSON у буфері out.
// Повертає довжину без нуля в кінці або 0, якщо out замалий
// (потрібно live_audio_message_size(pcm_len) байтів).
size_t live_build_audio(char *out, size_t out_size, const uint8_t *pcm, size_t pcm_len);
size_t live_audio_message_size(size_t pcm_len);

// Відповідь на виклик функції. result_json — об'єкт JSON, що його побачить модель.
// silent — для неблокувальної функції (tool_call.silent): додає scheduling SILENT.
// Рядок виділено malloc; NULL, якщо result_json не JSON або не вистачило пам'яті.
char *live_build_tool_response(const char *id, const char *name, const char *result_json, bool silent);

// Відповідь на кілька викликів одного toolCall одним повідомленням (див. tool_call.respond).
typedef struct {
    const char *id;
    const char *name;
    const char *result_json;   // об'єкт JSON
    bool silent;
} live_tool_result_t;

// Рядок виділено malloc; звільнити free(). NULL, якщо n == 0, якийсь result_json не є
// об'єктом JSON або не вистачило пам'яті.
char *live_build_tool_responses(const live_tool_result_t *results, size_t n);

// ---------------------------------------------------------------- закриття з'єднання

typedef enum {
    LIVE_CLOSE_NORMAL,      // 1000
    LIVE_CLOSE_OVERLOADED,  // модель перевантажена: спробувати резервну
    LIVE_CLOSE_QUOTA,       // вичерпано квоту: «Я втомилась, спробуй пізніше»
    LIVE_CLOSE_AUTH,        // поганий ключ або сервер закрив через бездіяльність
    LIVE_CLOSE_OTHER,       // решта: «Немає зв'язку»
} live_close_t;

live_close_t live_classify_close(int code, const char *reason);

// ---------------------------------------------------------------- base64

size_t live_base64_encoded_size(size_t len);   // без нуля в кінці
size_t live_base64_encode(char *out, const uint8_t *in, size_t len);
// Повертає кількість байтів або (size_t)-1, якщо вхід не base64.
size_t live_base64_decode(uint8_t *out, const char *in, size_t len);

#ifdef __cplusplus
}
#endif

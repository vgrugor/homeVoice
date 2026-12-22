// HomeVoice: каркас прошивки. Поки що перевіряє залізо: пам'ять, екран, динамік і мікрофон.
#include <inttypes.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "audio.h"
#include "display.h"
#include "mbedtls/base64.h"
#include "app.h"
#include "net.h"
#include "wakeword.h"
#include "live_core.h"

#if __has_include("secrets.h")
#include "secrets.h"
#define SECRETS_SOURCE "secrets.h"
#else
#include "secrets.example.h"
#define SECRETS_SOURCE "secrets.example.h (скопіюйте у secrets.h і заповніть)"
#endif

static const char *TAG = "homevoice";

// Вбудовано з tools/llm-eval/system_prompt.md (EMBED_TXTFILES додає нуль у кінці).
extern const char system_prompt_start[] asm("_binary_system_prompt_md_start");
extern const char system_prompt_end[] asm("_binary_system_prompt_md_end");
// Вбудовано з components/live/function_declarations.json.
extern const char function_declarations_start[] asm("_binary_function_declarations_json_start");

// Заготовлені фрази з assets/phrases (24 кГц, моно, 16 біт).
#define PHRASE(name)                                                     \
    extern const uint8_t name##_pcm_start[] asm("_binary_" #name "_pcm_start"); \
    extern const uint8_t name##_pcm_end[] asm("_binary_" #name "_pcm_end");
PHRASE(listen_1)
PHRASE(listen_2)
PHRASE(listen_3)
PHRASE(heard_1)
PHRASE(heard_2)
PHRASE(heard_3)
PHRASE(not_heard)
PHRASE(no_connection)
PHRASE(quota)
PHRASE(timer_fallback)
PHRASE(power_off)
PHRASE(power_on)
#define CLIP(name) {name##_pcm_start, (size_t)(name##_pcm_end - name##_pcm_start)}
#define listen_pcm_start listen_1_pcm_start
#define listen_pcm_end listen_1_pcm_end

#define TEST_RECORD_CHUNKS 30  // 3 с
// 1 — після запуску перевірити звук і екран (задачі 03 і 07); 0 — одразу слухати «Alexa».
#define RUN_HARDWARE_SELF_TEST 0

// Довжина префікса не більше max байтів, що не розрізає символ UTF-8 навпіл.
static size_t utf8_prefix_len(const char *s, size_t max)
{
    size_t n = strnlen(s, max);
    if (n < max) {
        return n;
    }
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
        n--;
    }
    return n;
}

// Тон 440 Гц на 24 кГц, 1 с, половина повної шкали (до обмеження гучності).
static void play_tone(void)
{
    int16_t buf[480];
    for (int frame = 0; frame < AUDIO_SPK_RATE / 480; frame++) {
        for (int i = 0; i < 480; i++) {
            int n = frame * 480 + i;
            buf[i] = (int16_t)(16384.0f * sinf(2.0f * (float)M_PI * 440.0f * n / AUDIO_SPK_RATE));
        }
        audio_play(buf, sizeof(buf), portMAX_DELAY);
    }
}

// Запис 16 кГц → динамік 24 кГц: лінійна інтерполяція 2:3.
static void play_recording(const int16_t *rec, size_t n)
{
    int16_t out[480];
    size_t k = 0;
    for (size_t j = 0; (j * 2) / 3 + 1 < n; j++) {
        size_t i = (j * 2) / 3;
        int frac = (int)((j * 2) % 3);  // 0, 1 або 2 третини між rec[i] і rec[i+1]
        out[k++] = (int16_t)((rec[i] * (3 - frac) + rec[i + 1] * frac) / 3);
        if (k == 480) {
            audio_play(out, sizeof(out), portMAX_DELAY);
            k = 0;
        }
    }
    audio_play(out, k * sizeof(out[0]), portMAX_DELAY);
}

// Запис у журнал base64-рядками між мітками, щоб tools/audio/pull_recording.py зберіг його у WAV.
static void dump_recording(const int16_t *rec, size_t n)
{
    printf("\nAUDIO_DUMP_BEGIN rate=%d samples=%u\n", AUDIO_MIC_RATE, (unsigned)n);
    const uint8_t *bytes = (const uint8_t *)rec;
    size_t total = n * sizeof(rec[0]);
    for (size_t off = 0; off < total; off += 570) {  // 570 байтів → рядок 760 символів
        unsigned char line[800];
        size_t len = 0;
        size_t part = total - off < 570 ? total - off : 570;
        mbedtls_base64_encode(line, sizeof(line), &len, bytes + off, part);
        printf("%.*s\n", (int)len, line);
        // Вивід у UART іде без драйвера й не віддає процесор: без паузи за ~10 с друку
        // спрацьовує сторожовий таймер задач.
        vTaskDelay(1);
    }
    printf("AUDIO_DUMP_END\n");
    fflush(stdout);
}

// Перевірка звуку (задача 03): тон, Заготовлена фраза, запис 3 с і його повтор.
__attribute__((unused)) static void audio_self_test(void)
{
    ESP_LOGI(TAG, "Тест звуку: гучність %d %%", audio_get_volume());

    display_show_phase(UI_PHASE_SPEAKING);
    ESP_LOGI(TAG, "1/4 Тон 440 Гц, 1 с");
    play_tone();
    audio_play_wait(pdMS_TO_TICKS(3000));
    vTaskDelay(pdMS_TO_TICKS(500));

    ESP_LOGI(TAG, "2/4 Заготовлена фраза «Слухаю»");
    audio_play(listen_pcm_start, (size_t)(listen_pcm_end - listen_pcm_start), portMAX_DELAY);
    audio_play_wait(pdMS_TO_TICKS(5000));

    size_t n = TEST_RECORD_CHUNKS * AUDIO_MIC_CHUNK;
    int16_t *rec = heap_caps_malloc(n * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!rec) {
        ESP_LOGE(TAG, "Немає пам'яті під запис");
        return;
    }
    display_show_phase(UI_PHASE_LISTENING);
    ESP_LOGI(TAG, "3/4 Запис 3 с — говори! (для перевірки слова — скажи «Alexa»)");
    audio_mic_flush();
    for (int c = 0; c < TEST_RECORD_CHUNKS; c++) {
        if (!audio_mic_read(rec + c * AUDIO_MIC_CHUNK, pdMS_TO_TICKS(1000))) {
            ESP_LOGE(TAG, "Мікрофон мовчить: шматок %d не прийшов", c);
            free(rec);
            return;
        }
    }
    int peak = 0;
    double sum = 0;
    size_t clipped = 0;
    for (size_t i = 0; i < n; i++) {
        int v = abs(rec[i]);
        peak = v > peak ? v : peak;
        sum += (double)rec[i] * rec[i];
        clipped += v >= 32767;
    }
    ESP_LOGI(TAG, "Запис: пік %d (%.0f%% шкали), RMS %.0f, перевантажених відліків %u",
             peak, peak * 100.0 / 32767, sqrt(sum / n), (unsigned)clipped);

    // Чи впізнає модель «Alexa» в цьому самому записі (відокремлює звук від коду, що слухає наживо).
    ESP_LOGI(TAG, "Модель знайшла «Alexa» в записі: %d раз(ів)", wakeword_detect_buffer(rec, n));

    display_show_phase(UI_PHASE_SPEAKING);
    ESP_LOGI(TAG, "4/4 Повтор запису");
    play_recording(rec, n);
    audio_play_wait(pdMS_TO_TICKS(5000));

    dump_recording(rec, n);
    free(rec);
    ESP_LOGI(TAG, "Тест звуку завершено. Щоб повторити, натисни RESET на платі.");
}

void app_main(void)
{
    uint32_t flash_size = 0;
    esp_flash_get_size(NULL, &flash_size);

    ESP_LOGI(TAG, "Флеш: %" PRIu32 " МБ", flash_size / (1024 * 1024));
    ESP_LOGI(TAG, "PSRAM: %u МБ, вільно %u КБ",
             (unsigned)(esp_psram_get_size() / (1024 * 1024)),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    ESP_LOGI(TAG, "Внутрішня RAM: вільно %u КБ",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

    size_t prompt_len = (size_t)(system_prompt_end - system_prompt_start) - 1;
    size_t shown = utf8_prefix_len(system_prompt_start, 80);
    ESP_LOGI(TAG, "Системна інструкція: %u байт, початок: «%.*s…»",
             (unsigned)prompt_len, (int)shown, system_prompt_start);

    ESP_LOGI(TAG, "Секрети з %s, Wi-Fi: %s", SECRETS_SOURCE, WIFI_SSID);
    // Київ, з переходом на літній час; час — з NTP після підключення до Wi-Fi.
    net_set_timezone("EET-2EEST,M3.5.0/3,M10.5.0/4");
    // Wi-Fi підключається у фоні, поки запускаються екран, звук і Слово активації.
    if (net_start(WIFI_SSID, WIFI_PASSWORD) != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi не запустився");
    }

    // Перевірка, що повідомлення setup для Gemini Live збирається з вбудованих даних.
    live_setup_t setup = {
        .model = "gemini-3.8-live",
        .voice = "Zephyr",
        .language = "uk-UA",
        .system_prompt = system_prompt_start,
        .function_declarations_json = function_declarations_start,
    };
    char *setup_json = live_build_setup(&setup);
    ESP_LOGI(TAG, "Повідомлення setup для Gemini Live: %u байт", (unsigned)(setup_json ? strlen(setup_json) : 0));
    free(setup_json);

    if (display_init() != ESP_OK) {
        ESP_LOGE(TAG, "Екран не запустився");
        return;
    }

    display_show_idle();
    if (audio_init() != ESP_OK) {
        ESP_LOGE(TAG, "Звук не запустився");
        return;
    }
#if RUN_HARDWARE_SELF_TEST
    // Записувати з увімкненим Wi-Fi: так видно, чи радіо дає наводки на мікрофон.
    ESP_LOGI(TAG, "Wi-Fi перед тестом звуку: %s", net_wait_connected(pdMS_TO_TICKS(10000)) ? "є" : "немає");
    audio_self_test();

    // Перевірка екрана (задача 07): усі емоції по черзі, потім спокій.
    for (int e = 0; e < UI_EMOTION_COUNT; e++) {
        display_show_emotion((ui_emotion_t)e);
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
    display_show_idle();
#endif
    // Асистент: «Alexa» → Звернення → Відповідь, Сесія тримається між Зверненнями (задача 08).
    // Заповнюється під час роботи (різниця адрес вбудованих файлів — не константа часу
    // компіляції), але static: app_run зберігає вказівник, а app_main потім повертається.
    static app_phrases_t phrases;
    phrases = (app_phrases_t){
        .listen = {CLIP(listen_1), CLIP(listen_2), CLIP(listen_3)},
        .heard = {CLIP(heard_1), CLIP(heard_2), CLIP(heard_3)},
        .not_heard = CLIP(not_heard),
        .no_connection = CLIP(no_connection),
        .quota = CLIP(quota),
        .timer_fallback = CLIP(timer_fallback),
        .power_off = CLIP(power_off),
        .power_on = CLIP(power_on),
    };
    const live_client_config_t client = {
        .api_key = GEMINI_API_KEY,
        .voice = "Zephyr",
        .language = "uk-UA",
        .system_prompt = system_prompt_start,
        .function_declarations_json = function_declarations_start,
    };
    app_run(&phrases, &client);
}

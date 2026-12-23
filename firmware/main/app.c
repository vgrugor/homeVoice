// Асистент: події від Слова активації, Gemini Live, програвача й годинника йдуть у машину
// станів (components/conversation), а її дії виконуються тут.
//
// Задачі й те, що вони роблять із машиною (усі виклики машини — під conv_lock):
// - wakeword: «Alexa» → CONV_EV_WAKE_WORD;
// - WebSocket (live_client): події Gemini Live → CONV_EV_*; звук Відповіді йде в динамік
//   просто тут, у дії CONV_ACT_PLAY_AUDIO;
// - worker: годинник (conv_tick), «програвач дограв» і всі дії, що чіпають з'єднання
//   (відкрити, закрити, «звуку більше не буде», відповіді на виклики функцій). Їх не можна
//   виконувати з задачі WebSocket: закриття з'єднання з його ж задачі неможливе;
// - mic: звук мікрофона на сервер, а поки з'єднання відкривається — у PSRAM наперед.
#include "app.h"
#include "alarm_store.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "ambient.h"
#include "audio.h"
#include "cJSON.h"
#include "conversation.h"
#include "display.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "live_client.h"
#include "driver/gpio.h"
#include "head.h"
#include "live_heap.h"
#include "live_tts.h"
#include "motion.h"
#include "net.h"
#include "power.h"
#include "power_store.h"
#include "servo.h"
#include "timers.h"
#include "wakeword.h"
#include "weather_fetch.h"
#include "lights.h"
#include "lights_fetch.h"

static const char *TAG = "app";

#define TICK_MS 20
// Звук, записаний наперед, поки відкривається Сесія (2–6 с на слабкому Wi-Fi).
#define BACKLOG_CHUNKS (CONV_MAX_UTTERANCE_MS / 100)

static const app_phrases_t *ph;
static conv_t conv;
static SemaphoreHandle_t conv_lock;
static volatile bool mic_on;         // дія CONV_ACT_MIC_STREAM
static volatile bool expect_done;    // у програвач щось поставлено, чекаємо, поки дограє
static int64_t wake_at;              // для журналу затримок
static int64_t speech_end_at;

// ---------------------------------------------------------------- черга задачі worker

typedef enum { CMD_CONNECT, CMD_DISCONNECT, CMD_END_AUDIO, CMD_TOOL } cmd_type_t;

typedef struct {
    cmd_type_t type;
    bool silent;       // TOOL: tool_call.silent, .respond і .last (live_core.h)
    bool respond;
    bool last;
    char model[32];
    char id[48];
    char name[32];
    char args[512];   // Оголошення таймера буває довгим
} cmd_t;

static QueueHandle_t cmds;

// ---------------------------------------------------------------- таймери

#define ANNOUNCEMENT_MAX_MS 8000
// Сигнал Дзвінка: три біпи 880 Гц по 150 мс з паузою 100 мс (spec.md).
#define SIGNAL_BEEPS 3
#define SIGNAL_BEEP_MS 150
#define SIGNAL_GAP_MS 100
#define SIGNAL_HZ 880

static int16_t *signal_pcm;
static size_t signal_len;          // у байтах
static volatile bool ring_expect_done;  // Дзвінок поставив щось у програвач

// Біпи з плавним початком і кінцем (5 мс), щоб динамік не клацав.
static void make_signal(void)
{
    const int per_beep = AUDIO_SPK_RATE * (SIGNAL_BEEP_MS + SIGNAL_GAP_MS) / 1000;
    const int tone = AUDIO_SPK_RATE * SIGNAL_BEEP_MS / 1000;
    const int ramp = AUDIO_SPK_RATE * 5 / 1000;
    int n = per_beep * SIGNAL_BEEPS;
    signal_pcm = heap_caps_calloc(n, sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!signal_pcm) {
        return;
    }
    for (int b = 0; b < SIGNAL_BEEPS; b++) {
        for (int i = 0; i < tone; i++) {
            float env = i < ramp ? (float)i / ramp : i > tone - ramp ? (float)(tone - i) / ramp : 1.0f;
            signal_pcm[b * per_beep + i] =
                (int16_t)(20000.0f * env * sinf(2.0f * (float)M_PI * SIGNAL_HZ * i / AUDIO_SPK_RATE));
        }
    }
    signal_len = (size_t)n * sizeof(int16_t);
}

// ---------------------------------------------------------------- Жарти на рух

// Датчик HC-SR501 (після руху тримає високий рівень час Time) і кнопка BOOT, що імітує його.
#define MOTION_PIR_GPIO 14
#define MOTION_BUTTON_GPIO 0
// Тихі години й часовий пояс (spec.md третього зрізу).
#define QUIET_START_MIN (23 * 60)
#define QUIET_END_MIN (8 * 60)
#define JOKE_MAX_MS 20000

static motion_t mot;
static volatile bool surprise_shown;  // здивоване обличчя на рух ще на екрані
static volatile bool ring_label_shown; // мітка Дзвінка чекає на Звернення
static const char *alexa_prompt;
static SemaphoreHandle_t speak_lock;   // Жарт або Повідомлення про Мережу: щось одне за раз
static volatile bool notice_playing;   // звучить Повідомлення
static volatile bool asleep_shown;     // на екрані Сон
static volatile bool head_moving;      // Голова рухається або щойно рухалася: не вірити датчику руху

// Мережа й Відключення: пише power_task, читають notice_task і get_power. Під power_lock.
static power_t pwr;
static SemaphoreHandle_t power_lock;

static void ring_play(const void *pcm, size_t len)
{
    audio_play(pcm, len, portMAX_DELAY);
    ring_expect_done = true;
}

// Ядро таймерів і озвучені Оголошення — під timers_lock.
static timers_t tmr;
static SemaphoreHandle_t timers_lock;
static struct {
    int id;          // 0 — вільно
    uint8_t *pcm;
    size_t len;
} announcements[TIMERS_CAPACITY * 2];
static live_tts_config_t tts_cfg;
// Будильники з NVS, що чекають часу з NTP (прочитано на старті).
static alarm_record_t pending_alarms[TIMERS_MAX_ALARMS];
static int pending_count;
static bool alarms_restored;

typedef struct {
    int id;
    char text[512];
} synth_job_t;

static QueueHandle_t synth_jobs;

static void free_announcement(int id)
{
    for (size_t i = 0; i < sizeof announcements / sizeof announcements[0]; i++) {
        if (announcements[i].id == id) {
            free(announcements[i].pcm);
            announcements[i].id = 0;
            announcements[i].pcm = NULL;
        }
    }
}

// Дії ядра таймерів (викликаються під timers_lock).
static void on_timers_action(void *ctx, const timers_action_t *a)
{
    switch (a->type) {
    case TIMERS_ACT_SYNTHESIZE: {
        synth_job_t job = {.id = a->id};
        timers_copy_text(job.text, a->text, sizeof job.text);
        if (xQueueSend(synth_jobs, &job, 0) != pdTRUE) {
            timers_announcement_done(&tmr, a->id, false);
        }
        break;
    }
    case TIMERS_ACT_DISCARD:
        free_announcement(a->id);
        alarm_store_erase(a->id);  // Будильник скасовано чи відзвучав; для Таймера запису немає
        break;
    case TIMERS_ACT_SHOW_RING:
        ESP_LOGI(TAG, "Дзвінок таймера «%s»", a->text);
        ring_label_shown = true;
        display_show_ring(a->text);
        break;
    case TIMERS_ACT_PLAY_SIGNAL:
        if (signal_pcm) {
            ring_play(signal_pcm, signal_len);
        } else {
            ring_expect_done = true;  // без сигналу — одразу далі
        }
        break;
    case TIMERS_ACT_PLAY_ANNOUNCEMENT: {
        bool found = false;
        for (size_t i = 0; i < sizeof announcements / sizeof announcements[0]; i++) {
            if (announcements[i].id == a->id) {
                ring_play(announcements[i].pcm, announcements[i].len);
                found = true;
            }
        }
        if (!found) {
            ring_play(ph->timer_fallback.pcm, ph->timer_fallback.len);
        }
        break;
    }
    case TIMERS_ACT_PLAY_FALLBACK:
        ring_play(ph->timer_fallback.pcm, ph->timer_fallback.len);
        break;
    }
}

// Озвучення Оголошень по одному, окремим з'єднанням поруч із Сесією.
static void synth_task(void *arg)
{
    synth_job_t job;
    for (;;) {
        xQueueReceive(synth_jobs, &job, portMAX_DELAY);
        uint8_t *pcm = NULL;
        size_t len = 0;
        bool ok = live_tts_say(&tts_cfg, job.text, &pcm, &len) == ESP_OK;
        xSemaphoreTake(timers_lock, portMAX_DELAY);
        bool keep = timers_announcement_done(&tmr, job.id, ok) && ok;
        if (keep) {
            keep = false;
            for (size_t i = 0; i < sizeof announcements / sizeof announcements[0]; i++) {
                if (announcements[i].id == 0) {
                    announcements[i].id = job.id;
                    announcements[i].pcm = pcm;
                    announcements[i].len = len;
                    keep = true;
                    break;
                }
            }
        }
        xSemaphoreGive(timers_lock);
        if (!keep) {
            free(pcm);  // Таймер уже скасовано або відзвучав
        }
    }
}

static void post(const cmd_t *cmd)
{
    if (xQueueSend(cmds, cmd, pdMS_TO_TICKS(100)) != pdTRUE) {
        ESP_LOGE(TAG, "Черга команд переповнена, команду %d втрачено", cmd->type);
    }
}

// ---------------------------------------------------------------- дії машини

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static const pcm_clip_t *phrase_clip(conv_phrase_t p)
{
    switch (p) {
    case CONV_PHRASE_LISTEN: return &ph->listen[esp_random() % 3];
    case CONV_PHRASE_HEARD: return &ph->heard[esp_random() % 3];
    case CONV_PHRASE_NOT_HEARD: return &ph->not_heard;
    case CONV_PHRASE_NO_CONNECTION: return &ph->no_connection;
    case CONV_PHRASE_QUOTA: return &ph->quota;
    }
    return &ph->no_connection;
}

static void on_action(void *ctx, const conv_action_t *a)
{
    switch (a->type) {
    case CONV_ACT_SHOW_IDLE:
        display_show_idle();
        break;
    case CONV_ACT_SHOW_PHASE:
        display_show_phase((ui_phase_t)a->phase);  // порядок Станів однаковий
        break;
    case CONV_ACT_WAKE_WORD:
        wakeword_set_enabled(a->on);
        // Слово активації вимикається на все Звернення й вмикається в спокої — те саме
        // «зайнято / вільно» потрібне Дзвінкам. Порядок м'ютексів: conv_lock → timers_lock.
        xSemaphoreTake(timers_lock, portMAX_DELAY);
        timers_handle(&tmr, a->on ? TIMERS_EV_IDLE : TIMERS_EV_BUSY, now_ms());
        xSemaphoreGive(timers_lock);
        break;
    case CONV_ACT_PLAY_PHRASE: {
        const pcm_clip_t *clip = phrase_clip(a->phrase);
        audio_play(clip->pcm, clip->len, portMAX_DELAY);
        expect_done = true;
        break;
    }
    case CONV_ACT_PLAY_AUDIO:
        if (speech_end_at) {
            ESP_LOGI(TAG, "Перший звук Відповіді через %lld мс після кінця фрази",
                     (esp_timer_get_time() - speech_end_at) / 1000);
            speech_end_at = 0;
        }
        audio_play(a->audio.pcm, a->audio.len, portMAX_DELAY);
        expect_done = true;
        break;
    case CONV_ACT_MIC_STREAM:
        mic_on = a->on;
        break;
    case CONV_ACT_END_AUDIO_STREAM:
        post(&(cmd_t){.type = CMD_END_AUDIO});
        break;
    case CONV_ACT_CONNECT: {
        cmd_t cmd = {.type = CMD_CONNECT};
        strlcpy(cmd.model, a->model, sizeof(cmd.model));
        ESP_LOGI(TAG, "Сигнал Wi-Fi: %d дБм", net_rssi());
        post(&cmd);
        break;
    }
    case CONV_ACT_DISCONNECT:
        post(&(cmd_t){.type = CMD_DISCONNECT});
        break;
    }
}

static void handle(const conv_event_t *e)
{
    xSemaphoreTake(conv_lock, portMAX_DELAY);
    conv_handle(&conv, e, now_ms());
    xSemaphoreGive(conv_lock);
}

static void handle_simple(conv_event_type_t type)
{
    handle(&(conv_event_t){.type = type});
}

// ---------------------------------------------------------------- події

static void on_wake(void *ctx)
{
    wake_at = esp_timer_get_time();
    // Будь-яке Звернення зупиняє поточний Дзвінок таймера.
    xSemaphoreTake(timers_lock, portMAX_DELAY);
    ring_label_shown = false;
    display_clear_ring();
    timers_handle(&tmr, TIMERS_EV_UTTERANCE, now_ms());
    xSemaphoreGive(timers_lock);
    handle_simple(CONV_EV_WAKE_WORD);
}

static void on_live_event(void *ctx, const live_event_t *ev)
{
    switch (ev->type) {
    case LIVE_EV_SETUP_DONE:
        live_heap_mark("Сесія готова");
        if (wake_at) {
            ESP_LOGI(TAG, "Сесія готова через %lld мс після «Alexa»", (esp_timer_get_time() - wake_at) / 1000);
        }
        handle_simple(CONV_EV_LIVE_READY);
        break;
    case LIVE_EV_SPEECH_STARTED:
        handle_simple(CONV_EV_SPEECH_STARTED);
        break;
    case LIVE_EV_SPEECH_ENDED:
        speech_end_at = esp_timer_get_time();
        handle_simple(CONV_EV_SPEECH_ENDED);
        break;
    case LIVE_EV_HEARD_TEXT:
        ESP_LOGI(TAG, "Почула: %s", ev->text.text);
        break;
    case LIVE_EV_SAID_TEXT:
        ESP_LOGI(TAG, "Каже: %s", ev->text.text);
        break;
    case LIVE_EV_AUDIO:
        handle(&(conv_event_t){.type = CONV_EV_AUDIO, .audio = {ev->audio.pcm, ev->audio.len}});
        break;
    case LIVE_EV_TOOL_CALL: {
        cmd_t cmd = {.type = CMD_TOOL, .silent = ev->tool_call.silent,
                     .respond = ev->tool_call.respond, .last = ev->tool_call.last};
        strlcpy(cmd.id, ev->tool_call.id ? ev->tool_call.id : "", sizeof(cmd.id));
        strlcpy(cmd.name, ev->tool_call.name, sizeof(cmd.name));
        strlcpy(cmd.args, ev->tool_call.args_json ? ev->tool_call.args_json : "{}", sizeof(cmd.args));
        post(&cmd);
        break;
    }
    case LIVE_EV_REPLY_DONE:
        live_heap_mark("Сесія: відповідь завершена");
        handle_simple(CONV_EV_REPLY_DONE);
        break;
    }
}

static void on_live_closed(void *ctx, live_close_t why)
{
    handle(&(conv_event_t){.type = CONV_EV_CLOSED, .close = why});
}

// ---------------------------------------------------------------- виклики функцій

static const char *EMOTIONS[] = {"neutral", "happy", "sad", "surprised", "thinking", "sleepy", "confused"};

// «ГГ:ХХ» (годину можна й однією цифрою). false — не той формат.
static bool parse_hhmm(const char *s, int *h, int *m)
{
    char extra;
    return s && sscanf(s, "%2d:%2d%c", h, m, &extra) == 2 && *h >= 0 && *h <= 23 && *m >= 0 && *m <= 59;
}

// Найближчий момент «h:m» за місцевим часом: сьогодні, якщо ще не настав, інакше завтра.
static time_t next_local(time_t now, int h, int m)
{
    struct tm tm;
    localtime_r(&now, &tm);
    tm.tm_hour = h;
    tm.tm_min = m;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;
    time_t at = mktime(&tm);
    if (at <= now) {
        tm.tm_mday++;
        tm.tm_hour = h;
        tm.tm_min = m;
        tm.tm_isdst = -1;
        at = mktime(&tm);
    }
    return at;
}

// Момент годинника ядра → настінний час «07:30». true — сьогодні, false — завтра.
static bool alarm_clock(uint32_t due, uint32_t now, char hhmm[8])
{
    time_t wall_now = time(NULL);
    // Будильник завжди рівно на хвилину, а обидва годинники розходяться на секунду-дві:
    // округлення до найближчої хвилини не дає «07:29» замість «07:30».
    time_t at = wall_now + (time_t)((int32_t)(due - now) / 1000) + 30;
    struct tm a, n;
    localtime_r(&at, &a);
    localtime_r(&wall_now, &n);
    strftime(hhmm, 8, "%H:%M", &a);
    return a.tm_yday == n.tm_yday;
}

static void describe_alarm(uint32_t due, uint32_t now, cJSON *o)
{
    char hhmm[8];
    bool today = alarm_clock(due, now, hhmm);
    cJSON_AddStringToObject(o, "at", hhmm);
    cJSON_AddStringToObject(o, "day", today ? "сьогодні" : "завтра");
}

static char *timer_function(const char *name, const cJSON *args)
{
    cJSON *res = cJSON_CreateObject();
    uint32_t now = now_ms();
    xSemaphoreTake(timers_lock, portMAX_DELAY);
    if (strcmp(name, "set_alarm") == 0) {
        int h, m, id = 0;
        if (!parse_hhmm(cJSON_GetStringValue(cJSON_GetObjectItem(args, "time")), &h, &m)) {
            cJSON_AddStringToObject(res, "error", "час у форматі ГГ:ХХ");
        } else if (!net_time_known()) {
            cJSON_AddStringToObject(res, "error", "час ще невідомий");
        } else {
            time_t wall_now = time(NULL);
            time_t wall_at = next_local(wall_now, h, m);
            uint32_t at = now + (uint32_t)(wall_at - wall_now) * 1000u;
            const char *label = cJSON_GetStringValue(cJSON_GetObjectItem(args, "label"));
            const char *announcement = cJSON_GetStringValue(cJSON_GetObjectItem(args, "announcement"));
            timers_result_t r = timers_set_alarm(&tmr, now, at, label, announcement, &id);
            if (r == TIMERS_OK) {
                static alarm_record_t rec;   // ~0,6 КБ: не на стеку; під timers_lock
                memset(&rec, 0, sizeof rec);
                rec.id = id;
                rec.at = wall_at;
                timers_copy_text(rec.label, label, sizeof rec.label);
                timers_copy_text(rec.announcement, announcement, sizeof rec.announcement);
                alarm_store_save(&rec);
                cJSON_AddNumberToObject(res, "id", id);
                describe_alarm(at, now, res);
            } else if (r == TIMERS_ERR_FULL) {
                cJSON_AddStringToObject(res, "error", "вже 5 будильників");
            } else {
                // лише якщо через перехід на літній/зимовий час вийшло понад 24 год
                cJSON_AddStringToObject(res, "error", "не далі ніж за 24 год");
            }
        }
    } else if (strcmp(name, "set_timer") == 0) {
        int id = 0;
        const cJSON *seconds = cJSON_GetObjectItem(args, "seconds");
        timers_result_t r = timers_set(&tmr, now, cJSON_IsNumber(seconds) ? seconds->valueint : 0,
                                       cJSON_GetStringValue(cJSON_GetObjectItem(args, "label")),
                                       cJSON_GetStringValue(cJSON_GetObjectItem(args, "announcement")), &id);
        if (r == TIMERS_OK) {
            cJSON_AddNumberToObject(res, "id", id);
        } else {
            cJSON_AddStringToObject(res, "error", r == TIMERS_ERR_FULL ? "вже 5 таймерів" : "від 1 с до 24 год");
        }
    } else if (strcmp(name, "list_timers") == 0) {
        timers_info_t info[TIMERS_CAPACITY];
        int n = timers_list(&tmr, now, info, TIMERS_CAPACITY);
        cJSON *timers = cJSON_AddArrayToObject(res, "timers");
        cJSON *alarms = cJSON_AddArrayToObject(res, "alarms");
        for (int i = 0; i < n; i++) {
            cJSON *o = cJSON_CreateObject();
            cJSON_AddNumberToObject(o, "id", info[i].id);
            cJSON_AddStringToObject(o, "label", info[i].label);
            if (info[i].kind == TIMERS_KIND_ALARM) {
                describe_alarm(info[i].due, now, o);
                cJSON_AddItemToArray(alarms, o);
            } else {
                cJSON_AddNumberToObject(o, "remaining_seconds", info[i].remaining_seconds);
                cJSON_AddItemToArray(timers, o);
            }
        }
    } else {  // cancel_timer
        const cJSON *id = cJSON_GetObjectItem(args, "id");
        if (cJSON_IsNumber(id) && timers_cancel(&tmr, id->valueint)) {
            cJSON_AddStringToObject(res, "result", "ok");
        } else {
            cJSON_AddStringToObject(res, "error", "немає таймера чи будильника з таким id");
        }
    }
    xSemaphoreGive(timers_lock);
    char *out = cJSON_PrintUnformatted(res);
    cJSON_Delete(res);
    return out;
}

static const char *WEEKDAYS[] = {"неділя", "понеділок", "вівторок", "середа", "четвер", "п'ятниця", "субота"};

// get_time: місцевий час із NTP (Київ).
static char *time_function(void)
{
    cJSON *res = cJSON_CreateObject();
    if (net_time_known()) {
        time_t now = time(NULL);
        struct tm local;
        localtime_r(&now, &local);
        char buf[16];
        strftime(buf, sizeof buf, "%H:%M", &local);
        cJSON_AddStringToObject(res, "time", buf);
        strftime(buf, sizeof buf, "%Y-%m-%d", &local);
        cJSON_AddStringToObject(res, "date", buf);
        cJSON_AddStringToObject(res, "weekday", WEEKDAYS[local.tm_wday]);
    } else {
        cJSON_AddStringToObject(res, "error", "час ще невідомий");
    }
    char *out = cJSON_PrintUnformatted(res);
    cJSON_Delete(res);
    return out;
}

// «сьогодні», «вчора» або дата, і «ГГ:ХХ»: так модель не рахує дні сама.
static void add_moment(cJSON *o, const char *day_key, const char *time_key, int64_t at, int64_t now)
{
    time_t t = (time_t)at, today = (time_t)now;
    struct tm tm, ref;
    localtime_r(&t, &tm);
    localtime_r(&today, &ref);
    char buf[16];
    strftime(buf, sizeof buf, "%Y-%m-%d", &tm);
    const char *day = buf;
    if (tm.tm_year == ref.tm_year && tm.tm_yday == ref.tm_yday) {
        day = "сьогодні";
    } else {
        ref.tm_mday--;
        ref.tm_hour = 12;   // подалі від переходу на літній час
        ref.tm_isdst = -1;
        mktime(&ref);
        if (tm.tm_year == ref.tm_year && tm.tm_yday == ref.tm_yday) {
            day = "вчора";
        }
    }
    cJSON_AddStringToObject(o, day_key, day);
    strftime(buf, sizeof buf, "%H:%M", &tm);
    cJSON_AddStringToObject(o, time_key, buf);
}

// get_power: чи є Мережа, відколи її немає або останнє Відключення.
static char *power_function(void)
{
    int64_t wall = net_time_known() ? (int64_t)time(NULL) : 0;
    xSemaphoreTake(power_lock, portMAX_DELAY);
    power_info_t info = power_info(&pwr, wall, now_ms());
    power_record_t last = pwr.record;
    int64_t lasted = power_last_seconds(&pwr);
    xSemaphoreGive(power_lock);

    char duration[POWER_DURATION_LEN];
    cJSON *res = cJSON_CreateObject();
    cJSON_AddBoolToObject(res, "mains", info.mains);
    if (!info.mains) {
        if (info.since && wall) {
            add_moment(res, "since_day", "since", info.since, wall);
        }
        if (info.seconds >= 0) {
            power_duration_text(info.seconds, duration, sizeof duration);
            cJSON_AddStringToObject(res, "duration", duration);
        }
    } else if (info.has_last && wall) {
        cJSON *o = cJSON_AddObjectToObject(res, "last_outage");
        add_moment(o, "from_day", "from", last.from, wall);
        add_moment(o, "to_day", "to", last.to, wall);
        power_duration_text(lasted, duration, sizeof duration);
        cJSON_AddStringToObject(o, "duration", duration);
    }
    char *out = cJSON_PrintUnformatted(res);
    cJSON_Delete(res);
    return out;
}

// Найближче з Таймерів і Будильників унизу екрана спокою: Таймер — відлік («чай 04:59» або
// «чай 1:04:59»), Будильник — час доби («підйом 07:30»).
static void update_countdown(void)
{
    static char shown[64];
    char text[64] = "";
    timers_info_t info[1];
    xSemaphoreTake(timers_lock, portMAX_DELAY);
    uint32_t now = now_ms();
    int n = timers_list(&tmr, now, info, 1);
    if (n > 0 && info[0].kind == TIMERS_KIND_ALARM) {
        char hhmm[8];
        alarm_clock(info[0].due, now, hhmm);
        snprintf(text, sizeof text, "%s%s%s", info[0].label, info[0].label[0] ? " " : "", hhmm);
    } else if (n > 0) {
        int s = info[0].remaining_seconds;
        if (s >= 3600) {
            snprintf(text, sizeof text, "%s %d:%02d:%02d", info[0].label, s / 3600, s / 60 % 60, s % 60);
        } else {
            snprintf(text, sizeof text, "%s %02d:%02d", info[0].label, s / 60, s % 60);
        }
    }
    xSemaphoreGive(timers_lock);
    if (strcmp(text, shown) != 0) {
        strlcpy(shown, text, sizeof shown);
        display_set_countdown(text);
    }
}

// Смужка вгорі: скільки лишилось до того, як пристрій сам закриє Сесію після тиші.
// Оновлюється, лише коли змінилась її ширина в пікселях (160 кроків за 110 с).
static void update_session_bar(void)
{
    static int shown_px = -1;
    int permille = 0;
    uint32_t now = now_ms();
    xSemaphoreTake(conv_lock, portMAX_DELAY);
    if (conv.connected) {
        if (conv.state == CONV_IDLE && conv.session_deadline) {
            int32_t left = (int32_t)(conv.session_deadline - now);
            permille = left > 0 ? (int)((int64_t)left * 1000 / CONV_SESSION_IDLE_MS) : 0;
        } else {
            permille = 1000;  // посеред Звернення відлік ще не почався
        }
    }
    xSemaphoreGive(conv_lock);
    int px = (160 * permille + 999) / 1000;
    if (px != shown_px) {
        shown_px = px;
        display_set_session(permille);
    }
}

// Результат виклику — у групову відповідь (live_client збирає відповіді одного toolCall).
static void reply(const cmd_t *call, const char *result)
{
    live_client_send_tool_response(call->id, call->name, result, call->silent, call->respond, call->last);
}

static void run_tool(const cmd_t *call)
{
    ESP_LOGI(TAG, "Функція %s(%s)", call->name, call->args);
    const char *result = "{\"result\":\"ще не вмію\"}";
    if (strcmp(call->name, "set_timer") == 0 || strcmp(call->name, "set_alarm") == 0 ||
        strcmp(call->name, "list_timers") == 0 || strcmp(call->name, "cancel_timer") == 0) {
        cJSON *args = cJSON_Parse(call->args);
        if (!args) {
            args = cJSON_CreateObject();  // зламаний JSON — як без аргументів: ядро скаже, що не так
        }
        char *res = timer_function(call->name, args);
        cJSON_Delete(args);
        ESP_LOGI(TAG, "  → %s", res);
        reply(call, res);
        cJSON_free(res);
        return;
    }
    if (strcmp(call->name, "get_weather") == 0) {
        // Блокує worker до WEATHER_TIMEOUT_MS, коли кеш застарів: модель однаково чекає відповіді.
        cJSON *args = cJSON_Parse(call->args);
        int day = weather_day_arg(args);
        cJSON_Delete(args);
        static weather_forecast_t forecast;   // ~0,3 КБ: не на стеку; лише з worker
        bool ok = day >= 0 && weather_fetch_get(&forecast);
        char *res = weather_result(ok ? &forecast : NULL, day);
        ESP_LOGI(TAG, "  → %s", res ? res : "(немає пам'яті)");
        reply(call, res ? res : "{\"error\":\"немає пам'яті\"}");
        cJSON_free(res);
        return;
    }
    if (lights_is_function(call->name)) {
        // Блокує worker до LIGHTS_TIMEOUT_MS: модель однаково чекає відповіді.
        char *res = lights_fetch_call(call->name, call->args);
        ESP_LOGI(TAG, "  → %s", res ? res : "(немає пам'яті)");
        reply(call, res ? res : "{\"error\":\"немає пам'яті\"}");
        cJSON_free(res);
        return;
    }
    if (strcmp(call->name, "get_time") == 0) {
        char *res = time_function();
        ESP_LOGI(TAG, "  → %s", res);
        reply(call, res);
        cJSON_free(res);
        return;
    }
    if (strcmp(call->name, "get_power") == 0) {
        char *res = power_function();
        ESP_LOGI(TAG, "  → %s", res);
        reply(call, res);
        cJSON_free(res);
        return;
    }
    if (strcmp(call->name, "show_text") == 0) {
        cJSON *args = cJSON_Parse(call->args);
        const char *text = cJSON_GetStringValue(cJSON_GetObjectItem(args, "text"));
        if (text) {
            display_show_text(text);
            result = "{\"result\":\"ok\"}";
        }
        cJSON_Delete(args);
    }
    if (strcmp(call->name, "show_emotion") == 0) {
        for (int i = 0; i < UI_EMOTION_COUNT; i++) {
            char needle[32];
            snprintf(needle, sizeof(needle), "\"%s\"", EMOTIONS[i]);
            if (strstr(call->args, needle)) {
                display_show_emotion((ui_emotion_t)i);
                result = "{\"result\":\"ok\"}";
            }
        }
    }
    reply(call, result);
}

// ---------------------------------------------------------------- задачі

// Будильники з NVS — у ядро, щойно відомий час (під timers_lock). Час у майбутньому — як були;
// пропущений не давніше 30 хв — дзвонить одразу; давніший чи зіпсований — стерти.
static void restore_alarms(uint32_t now)
{
    time_t wall = time(NULL);
    for (int i = 0; i < pending_count; i++) {
        const alarm_record_t *a = &pending_alarms[i];
        int64_t in_s = (int64_t)a->at - (int64_t)wall;
        timers_result_t r;
        if (in_s > 86400) {
            r = TIMERS_ERR_RANGE;
        } else if (in_s < -86400) {
            r = TIMERS_ERR_EXPIRED;   // давно: не рахуємо в мілісекундах, щоб не переповнити
        } else {
            r = timers_restore_alarm(&tmr, now, a->id, now + (uint32_t)(int32_t)(in_s * 1000), a->label,
                                     a->announcement);
        }
        char hhmm[8];
        struct tm tm;
        time_t at = (time_t)a->at;
        localtime_r(&at, &tm);
        strftime(hhmm, sizeof hhmm, "%H:%M", &tm);
        if (r == TIMERS_OK) {
            ESP_LOGI(TAG, "Відновлено Будильник %d «%s» на %s%s", a->id, a->label, hhmm,
                     in_s <= 0 ? ": пропущений, дзвонить одразу" : "");
        } else {
            ESP_LOGW(TAG, "Відкидаю Будильник %d «%s» на %s: %s", a->id, a->label, hhmm,
                     r == TIMERS_ERR_EXPIRED ? "пропущений давніше 30 хв"
                     : r == TIMERS_ERR_RANGE ? "далі ніж за 24 год"
                     : r == TIMERS_ERR_FULL  ? "вже 5 Будильників"
                                             : "id зайнятий");
            alarm_store_erase(a->id);
        }
    }
    pending_count = 0;
}

static void worker_task(void *arg)
{
    cmd_t cmd;
    for (;;) {
        while (xQueueReceive(cmds, &cmd, pdMS_TO_TICKS(TICK_MS)) == pdTRUE) {
            switch (cmd.type) {
            case CMD_CONNECT:
                live_client_connect(cmd.model);
                break;
            case CMD_DISCONNECT:
                live_client_disconnect();
                break;
            case CMD_END_AUDIO:
                live_client_end_audio();
                break;
            case CMD_TOOL:
                run_tool(&cmd);
                break;
            }
        }
        if (expect_done && !audio_is_playing()) {
            expect_done = false;
            handle_simple(CONV_EV_PLAYBACK_DONE);
        }
        xSemaphoreTake(conv_lock, portMAX_DELAY);
        conv_tick(&conv, now_ms());
        xSemaphoreGive(conv_lock);
        xSemaphoreTake(timers_lock, portMAX_DELAY);
        if (ring_expect_done && !audio_is_playing()) {
            ring_expect_done = false;
            timers_handle(&tmr, TIMERS_EV_PLAYBACK_DONE, now_ms());
        }
        if (!alarms_restored && net_time_known()) {
            alarms_restored = true;
            restore_alarms(now_ms());
        }
        timers_tick(&tmr, now_ms());
        xSemaphoreGive(timers_lock);
        update_countdown();
        update_session_bar();
    }
}

static void mic_task(void *arg)
{
    int16_t *backlog = heap_caps_malloc(BACKLOG_CHUNKS * AUDIO_MIC_CHUNK * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    static int16_t chunk[AUDIO_MIC_CHUNK];
    int backlog_count = 0;
    bool recording = false;
    for (;;) {
        // Записувати наперед: «Слухаю» відзвучало, а з'єднання ще відкривається.
        xSemaphoreTake(conv_lock, portMAX_DELAY);
        bool ahead = conv.state == CONV_CUE_LISTEN && conv.cue_done;
        xSemaphoreGive(conv_lock);
        bool streaming = mic_on;
        if (!ahead && !streaming) {
            recording = false;
            backlog_count = 0;
            vTaskDelay(pdMS_TO_TICKS(TICK_MS));
            continue;
        }
        if (!recording) {
            audio_mic_flush();  // у черзі — «Слухаю» з динаміка або звук до Слова активації
            recording = true;
        }
        if (!audio_mic_read(chunk, pdMS_TO_TICKS(500))) {
            continue;
        }
        if (streaming && live_client_ready()) {
            if (backlog_count) {
                ESP_LOGI(TAG, "Надсилаю %d мс звуку, записаного наперед", backlog_count * 100);
                for (int i = 0; i < backlog_count; i++) {
                    live_client_send_audio(backlog + i * AUDIO_MIC_CHUNK, AUDIO_MIC_CHUNK);
                }
                backlog_count = 0;
            }
            live_client_send_audio(chunk, AUDIO_MIC_CHUNK);
        } else if (backlog && backlog_count < BACKLOG_CHUNKS) {
            memcpy(backlog + backlog_count * AUDIO_MIC_CHUNK, chunk, sizeof(chunk));
            backlog_count++;
        }
    }
}

// Пристрій зайнятий для Жарту: Звернення, відкрита Сесія або Дзвінок (поточний чи в черзі).
// false — за wait не дочекалися м'ютекса, *busy не змінено.
static bool read_busy(bool *busy, TickType_t wait)
{
    if (xSemaphoreTake(conv_lock, wait) != pdTRUE) {
        return false;
    }
    bool talking = conv.state != CONV_IDLE || conv.connected || conv.connecting;
    xSemaphoreGive(conv_lock);
    if (xSemaphoreTake(timers_lock, wait) != pdTRUE) {
        return false;
    }
    *busy = talking || tmr.step != TIMERS_RING_NONE || tmr.queue_count > 0;
    xSemaphoreGive(timers_lock);
    return true;
}

static bool device_busy(void)
{
    bool busy = false;
    read_busy(&busy, portMAX_DELAY);
    return busy;
}

static void timers_event(timers_event_t e)
{
    xSemaphoreTake(timers_lock, portMAX_DELAY);
    timers_handle(&tmr, e, now_ms());
    xSemaphoreGive(timers_lock);
}

static void joke_audio(void *ctx, const uint8_t *pcm, size_t len)
{
    bool *started = ctx;
    if (!*started) {
        *started = true;
        display_show_phase(UI_PHASE_SPEAKING);
    }
    audio_play(pcm, len, portMAX_DELAY);
}

// Пристрій сам договорив. Якщо поки звучало, почалося Звернення, екран і Дзвінки веде воно.
static void done_speaking(bool spoke)
{
    xSemaphoreTake(conv_lock, portMAX_DELAY);
    bool idle = conv.state == CONV_IDLE;
    xSemaphoreGive(conv_lock);
    if (idle) {
        if (spoke) {
            display_show_idle();
        }
        timers_event(TIMERS_EV_IDLE);
    }
}

// Жарт на рух окремим коротким з'єднанням; звук грає, щойно надходить. true — прозвучав.
static bool tell_joke(void)
{
    xSemaphoreTake(speak_lock, portMAX_DELAY);
    timers_event(TIMERS_EV_BUSY);  // Дзвінок, що спливе зараз, дочекається кінця Жарту
    bool started = false;
    live_tts_config_t cfg = tts_cfg;
    cfg.system_prompt = alexa_prompt;
    cfg.max_ms = JOKE_MAX_MS;
    cfg.on_audio = joke_audio;
    cfg.ctx = &started;
    uint8_t *pcm = NULL;
    size_t len = 0;
    int64_t t0 = esp_timer_get_time();
    bool ok = live_tts_say(&cfg, "[подія: рух]", &pcm, &len) == ESP_OK;
    audio_play_wait(pdMS_TO_TICKS(JOKE_MAX_MS));
    ESP_LOGI(TAG, "Жарт на рух: %s, %u мс звуку, усього %lld мс", ok ? "прозвучав" : "не вдався",
             (unsigned)(len / 48), (esp_timer_get_time() - t0) / 1000);
    done_speaking(true);
    xSemaphoreGive(speak_lock);
    return ok;
}

// ---------------------------------------------------------------- Освітленість

// Фоторезистор GL5528: 3V3 → GL5528 → GPIO1 → 10 кОм → GND.
#define LIGHT_ADC_UNIT ADC_UNIT_1
#define LIGHT_ADC_CHANNEL ADC_CHANNEL_0   // GPIO1

static volatile bool room_lit;
static volatile int light_mv;

// Окремо від motion_task: та стоїть, поки звучить Жарт, і яскравість завмирала б.
static void light_task(void *arg)
{
    adc_oneshot_unit_handle_t adc;
    adc_cali_handle_t cali;
    adc_oneshot_unit_init_cfg_t unit_cfg = {.unit_id = LIGHT_ADC_UNIT};
    adc_oneshot_chan_cfg_t chan_cfg = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = LIGHT_ADC_UNIT,
        .chan = LIGHT_ADC_CHANNEL,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_oneshot_new_unit(&unit_cfg, &adc) != ESP_OK ||
        adc_oneshot_config_channel(adc, LIGHT_ADC_CHANNEL, &chan_cfg) != ESP_OK ||
        adc_cali_create_scheme_curve_fitting(&cali_cfg, &cali) != ESP_OK) {
        ESP_LOGE(TAG, "Датчик світла не запустився");
        vTaskDelete(NULL);
        return;
    }
    ambient_t amb;
    ambient_init(&amb, now_ms());
    int brightness_shown = amb.brightness;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(AMBIENT_SAMPLE_MS));
        int mv;
        if (adc_oneshot_get_calibrated_result(adc, cali, LIGHT_ADC_CHANNEL, &mv) != ESP_OK) {
            continue;
        }
        bool was_lit = amb.lit;
        ambient_sample(&amb, mv, device_busy(), now_ms());
        light_mv = amb.mv;
        room_lit = amb.lit;
        if (amb.lit != was_lit) {
            ESP_LOGI(TAG, "Освітленість: %s (%d мВ)", amb.lit ? "світло" : "темно", amb.mv);
        }
        if (amb.brightness != brightness_shown) {
            brightness_shown = amb.brightness;
            display_set_brightness(brightness_shown);
        }
        // Засинаючи, не перебивати здивоване обличчя: Сон почнеться після нього.
        if (amb.asleep != asleep_shown && !(amb.asleep && surprise_shown)) {
            asleep_shown = amb.asleep;
            display_set_asleep(asleep_shown);
            ESP_LOGI(TAG, "Сон: %s (%d мВ)", asleep_shown ? "заснула" : "прокинулася", amb.mv);
        }
    }
}

// ---------------------------------------------------------------- Мережа

// Оптопара PC817C на вході ДБЖ: колектор — GPIO13 і 4,7 кОм до 3V3, емітер — GND. Низький рівень —
// Мережа є. Внутрішня підтяжка до GND: без датчика рівень теж низький, і значка немає.
#define POWER_GPIO 13

// Повідомлення: до стількох мс на з'єднання і стільки ж на саму фразу. Зазвичай разом 8–12 с;
// з межею 12 с замість Gemini часом звучала Заготовлена фраза.
#define NOTICE_TIMEOUT_MS 20000
#define NOTICE_MAX_MS 15000


static void log_outage(const char *what, const power_record_t *r)
{
    char from[20] = "?", to[20] = "триває";
    struct tm tm;
    time_t t = (time_t)r->from;
    strftime(from, sizeof from, "%d.%m %H:%M:%S", localtime_r(&t, &tm));
    if (r->to) {
        t = (time_t)r->to;
        strftime(to, sizeof to, "%d.%m %H:%M:%S", localtime_r(&t, &tm));
    }
    ESP_LOGI(TAG, "%s: %s – %s", what, from, to);
}

// Окремо від motion_task: та стоїть, поки звучить Жарт, а відліки не мають зупинятися.
static void power_task(void *arg)
{
    gpio_config_t pin = {
        .pin_bit_mask = 1ULL << POWER_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
    };
    gpio_config(&pin);

    power_record_t saved;
    bool has_saved = power_store_load(&saved);
    if (has_saved) {
        log_outage("Відключення в NVS", &saved);
    }
    xSemaphoreTake(power_lock, portMAX_DELAY);
    power_init(&pwr, has_saved ? &saved : NULL);
    xSemaphoreGive(power_lock);
    bool mains_shown = true, outage_logged = pwr.outage;
    for (;;) {
        int minute = net_local_minute();
        power_input_t in = {
            .level = gpio_get_level(POWER_GPIO) == 0,
            .busy = device_busy() || mot.joking,
            .quiet = minute >= 0 && motion_is_quiet(minute, QUIET_START_MIN, QUIET_END_MIN),
            .wall = net_time_known() ? (int64_t)time(NULL) : 0,
        };
        xSemaphoreTake(power_lock, portMAX_DELAY);
        bool changed = power_sample(&pwr, &in, now_ms());
        xSemaphoreGive(power_lock);   // далі лише читання, а змінює pwr тільки ця задача
        if (pwr.mains != mains_shown) {
            mains_shown = pwr.mains;
            display_set_on_battery(!mains_shown);
            ESP_LOGI(TAG, "Мережа: %s", mains_shown ? "є" : "немає");
        }
        if (pwr.outage != outage_logged) {
            outage_logged = pwr.outage;
            ESP_LOGI(TAG, "Відключення %s", outage_logged ? "почалося" : "закінчилося");
        }
        if (changed && power_store_save(&pwr.record)) {
            log_outage("Відключення записано", &pwr.record);
        }
        vTaskDelay(pdMS_TO_TICKS(POWER_SAMPLE_MS));
    }
}

typedef struct {
    unsigned id;       // про яку зміну Мережі
    const void *pcm;   // NULL — ще не готове
    size_t len;
    uint8_t *own;      // пам'ять згенерованої фрази; NULL — Заготовлена
} notice_t;

static void drop_notice(notice_t *n)
{
    free(n->own);
    *n = (notice_t){0};
}

// Фразу пише Gemini; без зв'язку чи після помилки — Заготовлена. Звук збирається цілком, щоб збій
// посеред з'єднання не обірвав фразу.
static notice_t prepare_notice(power_notice_t kind, unsigned id, int64_t lasted)
{
    notice_t n = {.id = id};
    char text[128] = "[подія: світло вимкнули]";
    if (kind == POWER_NOTICE_ON) {
        strlcpy(text, "[подія: світло повернулося]", sizeof text);
        if (lasted >= 0) {
            char lasted_text[POWER_DURATION_LEN];
            power_duration_text(lasted, lasted_text, sizeof lasted_text);
            snprintf(text, sizeof text, "[подія: світло повернулося, не було %s]", lasted_text);
        }
    }
    ESP_LOGI(TAG, "Готую Повідомлення про Мережу: %s", text);
    if (net_connected()) {
        live_tts_config_t cfg = tts_cfg;
        cfg.system_prompt = alexa_prompt;
        cfg.max_ms = NOTICE_MAX_MS;
        cfg.timeout_ms = NOTICE_TIMEOUT_MS;
        if (live_tts_say(&cfg, text, &n.own, &n.len) == ESP_OK) {
            n.pcm = n.own;
            return n;
        }
        n.own = NULL;
    }
    const pcm_clip_t *clip = kind == POWER_NOTICE_OFF ? &ph->power_off : &ph->power_on;
    n.pcm = clip->pcm;
    n.len = clip->len;
    return n;
}

// true — прозвучало. false — саме зараз не можна: зайнято або Мережа щойно змінилася.
static bool say_notice(const notice_t *n)
{
    xSemaphoreTake(speak_lock, portMAX_DELAY);
    timers_event(TIMERS_EV_BUSY);   // спершу це, щоб Дзвінок не почався після перевірки
    bool ok = false;
    if (!device_busy() && !mot.joking) {
        notice_playing = true;
        xSemaphoreTake(power_lock, portMAX_DELAY);
        ok = power_notice_start(&pwr, n->id);
        xSemaphoreGive(power_lock);
    }
    if (ok) {
        ESP_LOGI(TAG, "Повідомлення про Мережу: %s, %u мс", n->own ? "від Gemini" : "Заготовлена фраза",
                 (unsigned)(n->len / 48));
        display_show_phase(UI_PHASE_SPEAKING);
        audio_play(n->pcm, n->len, portMAX_DELAY);
        audio_play_wait(pdMS_TO_TICKS(NOTICE_MAX_MS));
    }
    notice_playing = false;
    done_speaking(ok);
    xSemaphoreGive(speak_lock);
    return ok;
}

// Окремо від power_task: генерація триває до 40 с, а відліки датчика не мають зупинятися.
static void notice_task(void *arg)
{
    notice_t ready = {0};
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POWER_SAMPLE_MS));
        xSemaphoreTake(power_lock, portMAX_DELAY);
        power_notice_t kind = power_notice(&pwr);
        unsigned id = pwr.notice_id;
        bool waiting = power_notice_waiting(&pwr);
        int64_t lasted = power_last_seconds(&pwr);
        xSemaphoreGive(power_lock);

        if (ready.pcm && (ready.id != id || !waiting)) {
            ESP_LOGI(TAG, "Повідомлення про Мережу вже не потрібне");
            drop_notice(&ready);
        }
        if (kind == POWER_NOTICE_NONE) {
            continue;
        }
        if (!ready.pcm) {
            ready = prepare_notice(kind, id, lasted);   // за цей час усе могло змінитися: на нове коло
        } else if (say_notice(&ready)) {
            drop_notice(&ready);
        }
    }
}

// ---------------------------------------------------------------- Голова

static const char *const HEAD_POSES[] = {"вниз", "прямо", "вгору"};   // порядок head_pose_t

// Окремо від motion_task: та стоїть, поки звучить Жарт, а Голова тим часом рухається.
static void head_task(void *arg)
{
    head_t head;
    head_init(&head, now_ms());
    head_pose_t pose_shown = head.pose;
    bool busy = false;
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        // М'ютекси бувають зайняті секундами, поки звук чекає місця в буфері: тоді лишається
        // попереднє значення, щоб Голова не завмерла посеред руху.
        read_busy(&busy, 0);
        int minute = net_local_minute();
        head_input_t in = {
            .busy = busy,
            .speaking = mot.joking || notice_playing,
            .surprised = surprise_shown,
            .asleep = asleep_shown,
            .quiet = minute < 0 || motion_is_quiet(minute, QUIET_START_MIN, QUIET_END_MIN),
            .lit = room_lit,
        };
        head_tick(&head, &in, now_ms());
        head_moving = head.ignore_motion;   // раніше за перший імпульс
        servo_set_angle(head.angle);
        servo_set_pulse(head.pulse);
        if (head.pose != pose_shown) {
            pose_shown = head.pose;
            ESP_LOGI(TAG, "Голова: %s", HEAD_POSES[pose_shown]);
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(HEAD_TICK_MS));
    }
}

static void motion_task(void *arg)
{
    gpio_config_t pins = {
        .pin_bit_mask = (1ULL << MOTION_PIR_GPIO) | (1ULL << MOTION_BUTTON_GPIO),
        .mode = GPIO_MODE_INPUT,
    };
    gpio_config(&pins);
    gpio_set_pull_mode(MOTION_PIR_GPIO, GPIO_PULLDOWN_ONLY);   // без датчика — тиша
    gpio_set_pull_mode(MOTION_BUTTON_GPIO, GPIO_PULLUP_ONLY);  // BOOT замикає на GND
    int pir_prev = gpio_get_level(MOTION_PIR_GPIO);
    int button_prev = gpio_get_level(MOTION_BUTTON_GPIO);
    uint32_t silent_until = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
        int pir = gpio_get_level(MOTION_PIR_GPIO);
        int button = gpio_get_level(MOTION_BUTTON_GPIO);
        bool pir_rose = pir && !pir_prev;
        if (pir_rose && head_moving) {
            ESP_LOGI(TAG, "Рух (датчик): не враховано, рухалася Голова");
            pir_rose = false;
        }
        bool moved = pir_rose || (!button && button_prev);
        pir_prev = pir;
        button_prev = button;

        if (silent_until && (int32_t)(now_ms() - silent_until) >= 0) {
            silent_until = 0;
            if (!device_busy() && !notice_playing) {
                display_show_idle();
            }
            surprise_shown = false;
        }
        if (!moved) {
            continue;
        }
        int minute = net_local_minute();
        motion_conditions_t c = {
            .busy = device_busy() || notice_playing,
            .quiet = minute < 0 || motion_is_quiet(minute, QUIET_START_MIN, QUIET_END_MIN),
            .lit = room_lit,
            .online = net_connected(),
        };
        motion_decision_t d = motion_on_movement(&mot, &c, now_ms());
        ESP_LOGI(TAG, "Рух (%s), %s (%d мВ): %s", pir ? "датчик" : "кнопка",
                 c.lit ? "світло" : "темно", light_mv,
                 d == MOTION_JOKE ? "Жарт" : d == MOTION_SILENT ? "емоція без звуку" : "нічого");
        if (d == MOTION_JOKE) {
            bool ok = tell_joke();
            motion_joke_done(&mot, ok, now_ms());
            if (!ok) {
                d = MOTION_SILENT;
            }
        }
        if (d == MOTION_SILENT && !ring_label_shown) {  // мітку Дзвінка не перекривати
            surprise_shown = true;
            display_show_emotion(UI_EMOTION_SURPRISED);
            silent_until = now_ms() + MOTION_SILENT_MS;
        }
    }
}

void app_run(const app_phrases_t *phrases, const live_client_config_t *client)
{
    ph = phrases;
    live_heap_init();
    conv_lock = xSemaphoreCreateMutex();
    timers_lock = xSemaphoreCreateMutex();
    speak_lock = xSemaphoreCreateMutex();
    power_lock = xSemaphoreCreateMutex();
    cmds = xQueueCreate(16, sizeof(cmd_t));
    synth_jobs = xQueueCreate(TIMERS_CAPACITY, sizeof(synth_job_t));
    timers_init(&tmr, on_timers_action, NULL);
    // Будильники з NVS дочекаються часу з NTP, але їхні id зайняті вже зараз: Таймер, поставлений
    // до синхронізації, не має забрати id Будильника.
    pending_count = alarm_store_load(pending_alarms, TIMERS_MAX_ALARMS);
    for (int i = 0; i < pending_count; i++) {
        timers_reserve_ids(&tmr, pending_alarms[i].id);
    }
    if (pending_count > 0) {
        ESP_LOGI(TAG, "У NVS %d Будильник(и): відновлю, щойно буде час", pending_count);
    }
    motion_init(&mot);
    alexa_prompt = client->system_prompt;
    make_signal();
    tts_cfg = (live_tts_config_t){
        .api_key = client->api_key,
        .model = "gemini-3.8-live",
        .voice = client->voice,
        .language = client->language,
        .max_ms = ANNOUNCEMENT_MAX_MS,
        .timeout_ms = 20000,
    };

    conv_config_t conv_cfg = {
        .primary_model = "gemini-3.8-live",
        .fallback_model = "gemini-4-live",
        .on_action = on_action,
    };
    conv_init(&conv, &conv_cfg);

    live_client_config_t cfg = *client;
    cfg.on_event = on_live_event;
    cfg.on_closed = on_live_closed;
    cfg.ctx = NULL;
    if (live_client_init(&cfg) != ESP_OK || wakeword_start(on_wake, NULL) != ESP_OK) {
        ESP_LOGE(TAG, "Асистент не запустився");
        return;
    }
    xTaskCreate(worker_task, "worker", 8192, NULL, 6, NULL);  // 8 КБ: get_weather робить TLS-запит
    xTaskCreate(mic_task, "mic_up", 4096, NULL, 6, NULL);
    xTaskCreate(synth_task, "synth", 6144, NULL, 4, NULL);
    xTaskCreate(motion_task, "motion", 6144, NULL, 4, NULL);
    xTaskCreate(light_task, "light", 4096, NULL, 3, NULL);
    xTaskCreate(power_task, "power", 4096, NULL, 3, NULL);
    xTaskCreate(notice_task, "notice", 6144, NULL, 4, NULL);
    if (servo_init() == ESP_OK) {
        // Стек — у PSRAM: внутрішньої пам'яті впритул, і ще 4 КБ не лишають цілого блока на 8 КБ
        // для задачі WebSocket — Сесія не відкривається. Флеш ця задача не чіпає, тож так можна.
        if (xTaskCreateWithCaps(head_task, "head", 4096, NULL, 5, NULL,
                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            ESP_LOGE(TAG, "Задача Голови не запустилася");
        }
    } else {
        ESP_LOGE(TAG, "Привід Голови не запустився");   // решта працює й без нього
    }
    ESP_LOGI(TAG, "Готова. Скажи «Alexa»");
}

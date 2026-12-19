// Тести ядра Прогнозу: справжня відповідь Open-Meteo (test/fixtures/kyiv.json, Київ, 2026-12-19)
// і штучні відповіді з навмисними вадами. Результат get_weather порівнюється рядком цілком.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "weather.h"

static int failures;
static int checks;

#define CHECK(cond)                                                               \
    do {                                                                          \
        checks++;                                                                 \
        if (!(cond)) {                                                            \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                         \
    } while (0)

#define EXPECT_STR(got, want)                                                     \
    do {                                                                          \
        checks++;                                                                 \
        const char *got_ = (got);                                                 \
        if (!got_ || strcmp(got_, want) != 0) {                                   \
            failures++;                                                           \
            printf("  НЕ ПРОЙШЛО %s:%d\n    чекали: «%s»\n    маємо:  «%s»\n",  \
                   __FILE__, __LINE__, want, got_ ? got_ : "(NULL)");             \
        }                                                                         \
    } while (0)

// Результат get_weather для дня day; рядок живе до наступного виклику.
static const char *result(const weather_forecast_t *f, int day)
{
    static char buf[512];
    char *r = weather_result(f, day);
    snprintf(buf, sizeof buf, "%s", r ? r : "(NULL)");
    cJSON_free(r);
    return buf;
}

static char *read_file(const char *path, size_t *len)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    long n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    *len = fread(buf, 1, (size_t)n, fp);
    buf[*len] = 0;
    fclose(fp);
    return buf;
}

// ---------------------------------------------------------------- штучні відповіді

// Поля відповіді як сирий JSON; NULL — поле відсутнє.
typedef struct {
    const char *current;
    const char *time, *code, *tmax, *tmin, *psum, *pprob, *wind;
} doc_t;

static doc_t base(void)
{
    return (doc_t){
        .current = "{\"time\":\"2026-12-19T14:45\",\"temperature_2m\":-2.4,\"apparent_temperature\":-6.5,"
                   "\"weather_code\":71,\"wind_speed_10m\":4.4}",
        .time = "[\"2026-12-19\",\"2026-12-20\",\"2026-12-21\"]",
        .code = "[73,61,0]",
        .tmax = "[1.2,4.5,-0.4]",
        .tmin = "[-4.4,0.5,-7.6]",
        .psum = "[3.25,0.04,0.0]",
        .pprob = "[70,45,0]",
        .wind = "[7.4,2.5,0.49]",
    };
}

static void add(char *buf, size_t size, const char *key, const char *raw)
{
    if (!raw) {
        return;
    }
    size_t n = strlen(buf);
    snprintf(buf + n, size - n, "%s\"%s\":%s", buf[n - 1] == '{' ? "" : ",", key, raw);
}

// Розбирає штучну відповідь; false, якщо weather_parse її відкинув.
static bool parse(doc_t d, weather_forecast_t *f)
{
    char buf[1024] = "{\"latitude\":50.45";
    add(buf, sizeof buf, "current", d.current);
    strcat(buf, ",\"daily\":{");
    add(buf, sizeof buf, "time", d.time);
    add(buf, sizeof buf, "weather_code", d.code);
    add(buf, sizeof buf, "temperature_2m_max", d.tmax);
    add(buf, sizeof buf, "temperature_2m_min", d.tmin);
    add(buf, sizeof buf, "precipitation_sum", d.psum);
    add(buf, sizeof buf, "precipitation_probability_max", d.pprob);
    add(buf, sizeof buf, "wind_speed_10m_max", d.wind);
    strcat(buf, "}}");
    return weather_parse(buf, strlen(buf), f);
}

static bool parse_text(const char *s)
{
    weather_forecast_t f;
    return weather_parse(s, strlen(s), &f);
}

// ---------------------------------------------------------------- сценарії

static void real_response_three_days(void)
{
    size_t len = 0;
    char *json = read_file(FIXTURES_DIR "/kyiv.json", &len);
    CHECK(json != NULL);
    if (!json) {
        return;
    }
    weather_forecast_t f;
    CHECK(weather_parse(json, len, &f));
    EXPECT_STR(result(&f, 0),
               "{\"day\":\"сьогодні\",\"date\":\"2026-12-19\","
               "\"now\":{\"temp\":3,\"feels\":1,\"sky\":\"хмарно\",\"wind\":2},"
               "\"min\":2,\"max\":3,\"sky\":\"хмарно\",\"precip_prob\":0,\"precip_mm\":0,\"wind_max\":2}");
    EXPECT_STR(result(&f, 1),
               "{\"day\":\"завтра\",\"date\":\"2026-12-20\",\"min\":1,\"max\":3,\"sky\":\"туман\","
               "\"precip_prob\":0,\"precip_mm\":0,\"wind_max\":2}");
    EXPECT_STR(result(&f, 2),
               "{\"day\":\"післязавтра\",\"date\":\"2026-12-21\",\"min\":1,\"max\":6,\"sky\":\"туман\","
               "\"precip_prob\":3,\"precip_mm\":0,\"wind_max\":3}");

    // Обрізана відповідь (обірвалось з'єднання) — не JSON.
    CHECK(!weather_parse(json, len / 2, &f));
    free(json);
}

static void winter_day_and_rounding(void)
{
    weather_forecast_t f;
    CHECK(parse(base(), &f));
    // −2,4 → −2; −6,5 → −7 (від нуля); 4,4 → 4; −4,4 → −4; 3,25 → 3,3.
    EXPECT_STR(result(&f, 0),
               "{\"day\":\"сьогодні\",\"date\":\"2026-12-19\","
               "\"now\":{\"temp\":-2,\"feels\":-7,\"sky\":\"слабкий сніг\",\"wind\":4},"
               "\"min\":-4,\"max\":1,\"sky\":\"сніг\",\"precip_prob\":70,\"precip_mm\":3.3,\"wind_max\":7}");
    // 0,5 → 1; 2,5 → 3; 0,04 → 0.
    EXPECT_STR(result(&f, 1),
               "{\"day\":\"завтра\",\"date\":\"2026-12-20\",\"min\":1,\"max\":5,\"sky\":\"слабкий дощ\","
               "\"precip_prob\":45,\"precip_mm\":0,\"wind_max\":3}");
    // −0,4 → 0 без «−0»; −7,6 → −8; 0,49 → 0.
    EXPECT_STR(result(&f, 2),
               "{\"day\":\"післязавтра\",\"date\":\"2026-12-21\",\"min\":-8,\"max\":0,\"sky\":\"ясно\","
               "\"precip_prob\":0,\"precip_mm\":0,\"wind_max\":0}");
}

static void now_only_today(void)
{
    weather_forecast_t f;
    CHECK(parse(base(), &f));
    CHECK(strstr(result(&f, 0), "\"now\"") != NULL);
    CHECK(strstr(result(&f, 1), "\"now\"") == NULL);
    CHECK(strstr(result(&f, 2), "\"now\"") == NULL);
}

static void every_wmo_code(void)
{
    static const struct {
        int code;
        const char *sky;
    } want[] = {
        {0, "ясно"}, {1, "переважно ясно"}, {2, "мінлива хмарність"}, {3, "хмарно"},
        {45, "туман"}, {48, "туман"},
        {51, "мряка"}, {53, "мряка"}, {55, "мряка"},
        {56, "крижана мряка"}, {57, "крижана мряка"},
        {61, "слабкий дощ"}, {63, "дощ"}, {65, "сильний дощ"},
        {66, "крижаний дощ"}, {67, "крижаний дощ"},
        {71, "слабкий сніг"}, {73, "сніг"}, {75, "сильний сніг"},
        {77, "снігова крупа"},
        {80, "злива"}, {81, "злива"}, {82, "сильна злива"},
        {85, "снігопад"}, {86, "снігопад"},
        {95, "гроза"}, {96, "гроза з градом"}, {99, "гроза з градом"},
        {4, "невідомо"}, {-1, "невідомо"}, {100, "невідомо"},
    };
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        EXPECT_STR(weather_sky(want[i].code), want[i].sky);
    }
}

static int day_of(const char *args_json)
{
    cJSON *args = cJSON_Parse(args_json);
    int d = weather_day_arg(args);
    cJSON_Delete(args);
    return d;
}

static void day_argument(void)
{
    CHECK(day_of("{\"day\":0}") == 0);
    CHECK(day_of("{\"day\":1}") == 1);
    CHECK(day_of("{\"day\":2}") == 2);
    CHECK(day_of("{\"day\":2.0}") == 2);
    CHECK(day_of("{\"day\":3}") == -1);
    CHECK(day_of("{\"day\":-1}") == -1);
    CHECK(day_of("{\"day\":1.5}") == -1);
    CHECK(day_of("{\"day\":\"1\"}") == -1);
    CHECK(day_of("{\"day\":null}") == -1);
    CHECK(day_of("{}") == -1);
    CHECK(day_of("{\"day\":1e300}") == -1);
    CHECK(weather_day_arg(NULL) == -1);

    weather_forecast_t f;
    CHECK(parse(base(), &f));
    EXPECT_STR(result(&f, -1), "{\"error\":\"день від 0 до 2\"}");
    EXPECT_STR(result(&f, 3), "{\"error\":\"день від 0 до 2\"}");
}

static void service_unavailable(void)
{
    EXPECT_STR(result(NULL, 1), "{\"error\":\"сервіс погоди не відповідає\"}");
    // Неправильний день важливіший: модель має виправити запит, а не чекати сервісу.
    EXPECT_STR(result(NULL, 5), "{\"error\":\"день від 0 до 2\"}");
}

static void broken_responses(void)
{
    weather_forecast_t f;
    CHECK(!parse_text(""));
    CHECK(!parse_text("<html>502 Bad Gateway</html>"));
    CHECK(!parse_text("{\"error\":true,\"reason\":\"Latitude must be in range\"}"));
    CHECK(!parse_text("{\"daily\":[]}"));
    CHECK(!parse_text("[]"));
    CHECK(!weather_parse(NULL, 0, &f));

    doc_t d;
    d = base(); d.time = "[\"2026-12-19\",\"2026-12-20\"]";       CHECK(!parse(d, &f));  // два дні
    d = base(); d.code = "[73,61]";                                 CHECK(!parse(d, &f));
    d = base(); d.tmax = "[1.2,null,-0.4]";                         CHECK(!parse(d, &f));
    d = base(); d.tmin = NULL;                                      CHECK(!parse(d, &f));
    d = base(); d.time = "[20261219,20261220,20261221]";            CHECK(!parse(d, &f));
    d = base(); d.time = "[\"2026-12-19T00:00\",\"2026-12-20\",\"2026-12-21\"]"; CHECK(!parse(d, &f));
    d = base(); d.code = "[\"73\",61,0]";                           CHECK(!parse(d, &f));
    d = base(); d.tmax = "{\"0\":1}";                               CHECK(!parse(d, &f));
}

static void optional_fields_dropped(void)
{
    weather_forecast_t f;
    doc_t d = base();
    d.current = NULL;
    d.pprob = "[null,45,0]";
    d.psum = NULL;
    d.wind = "[7.4,null,\"x\"]";
    CHECK(parse(d, &f));
    EXPECT_STR(result(&f, 0),
               "{\"day\":\"сьогодні\",\"date\":\"2026-12-19\",\"min\":-4,\"max\":1,\"sky\":\"сніг\",\"wind_max\":7}");
    EXPECT_STR(result(&f, 1),
               "{\"day\":\"завтра\",\"date\":\"2026-12-20\",\"min\":1,\"max\":5,\"sky\":\"слабкий дощ\",\"precip_prob\":45}");
    EXPECT_STR(result(&f, 2),
               "{\"day\":\"післязавтра\",\"date\":\"2026-12-21\",\"min\":-8,\"max\":0,\"sky\":\"ясно\",\"precip_prob\":0}");

    // Null у поточній погоді — день 0 без now, решта на місці.
    d = base();
    d.current = "{\"temperature_2m\":null,\"apparent_temperature\":-6.5,\"weather_code\":71,\"wind_speed_10m\":4.4}";
    CHECK(parse(d, &f));
    CHECK(strstr(result(&f, 0), "\"now\"") == NULL);
    CHECK(strstr(result(&f, 0), "\"min\":-4") != NULL);
}

int main(void)
{
    real_response_three_days();
    winter_day_and_rounding();
    now_only_today();
    every_wmo_code();
    day_argument();
    service_unavailable();
    broken_responses();
    optional_fields_dropped();
    printf("\n%d перевірок, %d не пройшло\n", checks, failures);
    return failures ? 1 : 0;
}

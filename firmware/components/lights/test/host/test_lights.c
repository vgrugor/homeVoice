// Тести ядра Світильників. Відповіді плати — справжні, з вуличної плати 2026-12-19 (curl),
// плюс штучні з навмисними вадами. Результат для моделі порівнюється рядком цілком.
#include <stdio.h>
#include <string.h>

#include "lights.h"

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

// ---------------------------------------------------------------- запит

// Шлях запиту або «помилка: …»; рядок живе до наступного виклику.
static const char *request(const char *name, const char *args_json)
{
    static char buf[128];
    cJSON *args = args_json ? cJSON_Parse(args_json) : NULL;
    lights_request_t req = {.path = "не змінено"};
    const char *err = lights_request(name, args, &req);
    cJSON_Delete(args);
    if (err) {
        snprintf(buf, sizeof buf, "помилка: %s", err);
    } else {
        snprintf(buf, sizeof buf, "%s %s %s", lights_place_name(req.place), req.post ? "POST" : "GET",
                 req.path);
    }
    return buf;
}

static void test_get_lights_reads_state(void)
{
    EXPECT_STR(request("get_lights", "{\"place\":\"outdoor\"}"), "outdoor GET /api/state");
}

static void test_set_light_builds_zone_and_level(void)
{
    EXPECT_STR(request("set_light", "{\"place\":\"outdoor\",\"zone\":\"all\",\"level\":50}"),
               "outdoor POST /api/light?zone=all&level=50");
    EXPECT_STR(request("set_light", "{\"place\":\"outdoor\",\"zone\":\"front\",\"level\":100}"),
               "outdoor POST /api/light?zone=front&level=100");
    EXPECT_STR(request("set_light", "{\"place\":\"outdoor\",\"zone\":\"middle\",\"level\":0}"),
               "outdoor POST /api/light?zone=middle&level=0");
    EXPECT_STR(request("set_light", "{\"place\":\"outdoor\",\"zone\":\"back\",\"level\":7.0}"),
               "outdoor POST /api/light?zone=back&level=7");
}

static void test_set_light_timer_builds_minutes(void)
{
    EXPECT_STR(request("set_light_timer", "{\"place\":\"outdoor\",\"minutes\":30}"),
               "outdoor POST /api/timer?minutes=30");
    EXPECT_STR(request("set_light_timer", "{\"place\":\"outdoor\",\"minutes\":0}"),
               "outdoor POST /api/timer?minutes=0");
    EXPECT_STR(request("set_light_timer", "{\"place\":\"outdoor\",\"minutes\":240}"),
               "outdoor POST /api/timer?minutes=240");
}

static void test_place_must_be_known(void)
{
    const char *want = "помилка: place — лише outdoor";
    EXPECT_STR(request("get_lights", "{}"), want);
    EXPECT_STR(request("get_lights", NULL), want);
    EXPECT_STR(request("get_lights", "{\"place\":\"indoor\"}"), want);   // шафа — пізніше
    EXPECT_STR(request("get_lights", "{\"place\":\"Outdoor\"}"), want);
    EXPECT_STR(request("get_lights", "{\"place\":1}"), want);
}

static void test_zone_and_level_are_checked(void)
{
    EXPECT_STR(request("set_light", "{\"place\":\"outdoor\",\"level\":50}"),
               "помилка: zone — all, front, middle чи back");
    EXPECT_STR(request("set_light", "{\"place\":\"outdoor\",\"zone\":\"garage\",\"level\":50}"),
               "помилка: zone — all, front, middle чи back");
    const char *bad_levels[] = {"", ",\"level\":101", ",\"level\":-1", ",\"level\":5.5",
                                ",\"level\":\"50\"", ",\"level\":null"};
    for (size_t i = 0; i < sizeof bad_levels / sizeof bad_levels[0]; i++) {
        char args[96];
        snprintf(args, sizeof args, "{\"place\":\"outdoor\",\"zone\":\"all\"%s}", bad_levels[i]);
        EXPECT_STR(request("set_light", args), "помилка: level — ціле від 0 до 100");
    }
}

static void test_minutes_are_checked(void)
{
    const char *want = "помилка: minutes — ціле від 0 до 240";
    EXPECT_STR(request("set_light_timer", "{\"place\":\"outdoor\"}"), want);
    EXPECT_STR(request("set_light_timer", "{\"place\":\"outdoor\",\"minutes\":241}"), want);
    EXPECT_STR(request("set_light_timer", "{\"place\":\"outdoor\",\"minutes\":-5}"), want);
    EXPECT_STR(request("set_light_timer", "{\"place\":\"outdoor\",\"minutes\":0.5}"), want);
}

static void test_unknown_function_is_refused(void)
{
    CHECK(lights_is_function("get_lights"));
    CHECK(lights_is_function("set_light"));
    CHECK(lights_is_function("set_light_timer"));
    CHECK(!lights_is_function("get_weather"));
    CHECK(!lights_is_function(NULL));
    EXPECT_STR(request("get_weather", "{\"place\":\"outdoor\"}"), "помилка: невідома функція");
}

// ---------------------------------------------------------------- відповідь плати

static const char *result(int status, const char *body)
{
    static char buf[256];
    char *r = lights_result(status, body, body ? strlen(body) : 0);
    snprintf(buf, sizeof buf, "%s", r ? r : "(NULL)");
    cJSON_free(r);
    return buf;
}

#define NO_RESPONSE "{\"error\":\"світильник не відповідає\"}"

static void test_state_right_after_boot(void)
{
    EXPECT_STR(result(200, "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0,\"back\":0},"
                           "\"timer_remaining_s\":null,\"temperature_c\":null}"),
               "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0,\"back\":0},"
               "\"timer_remaining_min\":null,\"temperature_c\":null}");
}

static void test_state_with_mixed_zones_and_timer(void)
{
    EXPECT_STR(result(200, "{\"levels\":{\"all\":null,\"front\":40,\"middle\":10,\"back\":20},"
                           "\"timer_remaining_s\":1800,\"temperature_c\":-0.44}"),
               "{\"levels\":{\"all\":null,\"front\":40,\"middle\":10,\"back\":20},"
               "\"timer_remaining_min\":30,\"temperature_c\":-0.4}");
}

static void test_timer_rounds_up_to_minutes(void)
{
    const char *fmt = "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0,\"back\":0},"
                      "\"timer_remaining_s\":%s,\"temperature_c\":3.25}";
    char body[160];
    snprintf(body, sizeof body, fmt, "1");
    CHECK(strstr(result(200, body), "\"timer_remaining_min\":1,") != NULL);
    snprintf(body, sizeof body, fmt, "60");
    CHECK(strstr(result(200, body), "\"timer_remaining_min\":1,") != NULL);
    snprintf(body, sizeof body, fmt, "61");
    CHECK(strstr(result(200, body), "\"timer_remaining_min\":2,") != NULL);
    snprintf(body, sizeof body, fmt, "0");
    CHECK(strstr(result(200, body), "\"timer_remaining_min\":0,") != NULL);
    CHECK(strstr(result(200, body), "\"temperature_c\":3.3}") != NULL);
}

static void test_board_error_is_passed_on(void)
{
    EXPECT_STR(result(400, "{\"error\":\"unknown_zone\"}"), "{\"error\":\"unknown_zone\"}");
    EXPECT_STR(result(400, "{\"error\":\"invalid_minutes\"}"), "{\"error\":\"invalid_minutes\"}");
    EXPECT_STR(result(400, "Bad Request"), NO_RESPONSE);
    EXPECT_STR(result(400, "{\"error\":3}"), NO_RESPONSE);
}

static void test_no_or_unexpected_response(void)
{
    EXPECT_STR(result(0, NULL), NO_RESPONSE);
    EXPECT_STR(result(404, "Not found"), NO_RESPONSE);
    EXPECT_STR(result(500, ""), NO_RESPONSE);
    EXPECT_STR(result(200, "<!DOCTYPE html>"), NO_RESPONSE);   // стара прошивка без API: сторінка
    EXPECT_STR(result(200, "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0,\"back\":0},\"timer_remaining_s\":null,"),
               NO_RESPONSE);
}

static void test_state_outside_contract_is_refused(void)
{
    const char *bodies[] = {
        "{}",
        "{\"levels\":{\"front\":0,\"middle\":0,\"back\":0},\"timer_remaining_s\":null,\"temperature_c\":null}",
        "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0},\"timer_remaining_s\":null,\"temperature_c\":null}",
        "{\"levels\":{\"all\":0,\"front\":101,\"middle\":0,\"back\":0},\"timer_remaining_s\":null,\"temperature_c\":null}",
        "{\"levels\":{\"all\":0,\"front\":\"0\",\"middle\":0,\"back\":0},\"timer_remaining_s\":null,\"temperature_c\":null}",
        "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0,\"back\":0},\"timer_remaining_s\":-1,\"temperature_c\":null}",
        "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0,\"back\":0},\"temperature_c\":null}",
        "{\"levels\":{\"all\":0,\"front\":0,\"middle\":0,\"back\":0},\"timer_remaining_s\":null,\"temperature_c\":\"x\"}",
    };
    for (size_t i = 0; i < sizeof bodies / sizeof bodies[0]; i++) {
        EXPECT_STR(result(200, bodies[i]), NO_RESPONSE);
    }
}

static void test_error_helper(void)
{
    char *r = lights_error("світильник не налаштований");
    EXPECT_STR(r, "{\"error\":\"світильник не налаштований\"}");
    cJSON_free(r);
}

int main(void)
{
    test_get_lights_reads_state();
    test_set_light_builds_zone_and_level();
    test_set_light_timer_builds_minutes();
    test_place_must_be_known();
    test_zone_and_level_are_checked();
    test_minutes_are_checked();
    test_unknown_function_is_refused();
    test_state_right_after_boot();
    test_state_with_mixed_zones_and_timer();
    test_timer_rounds_up_to_minutes();
    test_board_error_is_passed_on();
    test_no_or_unexpected_response();
    test_state_outside_contract_is_refused();
    test_error_helper();
    printf("%s: %d перевірок, %d не пройшли\n", failures ? "ПРОВАЛ" : "OK", checks, failures);
    return failures ? 1 : 0;
}

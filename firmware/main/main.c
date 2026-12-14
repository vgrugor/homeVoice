// HomeVoice: каркас прошивки. Поки що лише перевіряє залізо й вбудовані дані.
#include <inttypes.h>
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

#include "display.h"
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

    // Тестовий режим екрана (задача 07): спокій і три Стани по черзі, щосекунди.
    for (int step = 0;; step = (step + 1) % 4) {
        if (step == 0) {
            display_show_idle();
        } else {
            display_show_phase((ui_phase_t)(step - 1));
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

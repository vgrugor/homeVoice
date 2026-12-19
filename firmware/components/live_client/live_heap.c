#include "live_heap.h"

#include <stdint.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "heap";

#define DMA_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)
#define SAMPLE_MS 20

static volatile size_t min_free = SIZE_MAX, min_block = SIZE_MAX;

static void on_alloc_failed(size_t size, uint32_t caps, const char *func)
{
    // Без ESP_LOG: колбек може бути викликаний з будь-якого контексту, лишаємо найпростіше.
    esp_rom_printf("heap: не виділено %u Б (caps 0x%x) у %s, задача %s; DMA вільно %u, блок %u\n",
                   (unsigned)size, (unsigned)caps, func ? func : "?", pcTaskGetName(NULL),
                   (unsigned)heap_caps_get_free_size(DMA_CAPS),
                   (unsigned)heap_caps_get_largest_free_block(DMA_CAPS));
}

static void sampler_task(void *arg)
{
    for (;;) {
        size_t f = heap_caps_get_free_size(DMA_CAPS);
        size_t b = heap_caps_get_largest_free_block(DMA_CAPS);
        if (f < min_free) {
            min_free = f;
        }
        if (b < min_block) {
            min_block = b;
        }
        vTaskDelay(pdMS_TO_TICKS(SAMPLE_MS));
    }
}

void live_heap_init(void)
{
    heap_caps_register_failed_alloc_callback(on_alloc_failed);
    xTaskCreate(sampler_task, "heap_mon", 2560, NULL, 2, NULL);
    live_heap_mark("старт");
}

void live_heap_mark(const char *where)
{
    size_t f = heap_caps_get_free_size(DMA_CAPS);
    size_t b = heap_caps_get_largest_free_block(DMA_CAPS);
    size_t mf = min_free < f ? min_free : f;   // між мітками могло не бути жодного виміру
    size_t mb = min_block < b ? min_block : b;
    ESP_LOGI(TAG, "%s: DMA вільно %u, блок %u; з минулої мітки мін. вільно %u, мін. блок %u; PSRAM %u",
             where, (unsigned)f, (unsigned)b, (unsigned)mf, (unsigned)mb,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    min_free = SIZE_MAX;
    min_block = SIZE_MAX;
}

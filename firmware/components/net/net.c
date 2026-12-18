#include "net.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"

static const char *TAG = "net";

#define CONNECTED_BIT BIT0
// Пауза між спробами після обриву: від 1 с, подвоюється до 30 с.
#define RETRY_MIN_MS 1000
#define RETRY_MAX_MS 30000

static EventGroupHandle_t events;
static esp_timer_handle_t retry_timer;
static int retry_ms = RETRY_MIN_MS;

static int last_reason;
static volatile bool time_known;
static bool sntp_started;

static void on_time_sync(struct timeval *tv)
{
    time_known = true;
    time_t now = tv->tv_sec;
    struct tm local;
    localtime_r(&now, &local);
    char buf[32];
    strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &local);
    ESP_LOGI(TAG, "Час синхронізовано: %s", buf);
}

static void retry_cb(void *arg)
{
    if (last_reason == WIFI_REASON_NO_AP_FOUND) {
        // Мережу не знайдено: подивимось, які мережі плата бачить (а потім підключимось знову).
        if (esp_wifi_scan_start(NULL, false) == ESP_OK) {
            return;
        }
    }
    esp_wifi_connect();
}

static void log_scan(void)
{
    uint16_t n = 12;
    wifi_ap_record_t aps[12];
    if (esp_wifi_scan_get_ap_records(&n, aps) == ESP_OK) {
        ESP_LOGW(TAG, "Видно мереж: %u", n);
        for (int i = 0; i < n; i++) {
            ESP_LOGW(TAG, "  «%s» канал %d, %d дБм", (const char *)aps[i].ssid, aps[i].primary, aps[i].rssi);
        }
    }
    esp_wifi_connect();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        // Не викликати тут esp_wifi_set_bandwidth(WIFI_BW20): на ESP-IDF 6.1.1 після цього
        // сканування не бачить жодної мережі (перевірено на платі).
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        last_reason = d->reason;
        bool was_connected = xEventGroupGetBits(events) & CONNECTED_BIT;
        xEventGroupClearBits(events, CONNECTED_BIT);
        if (was_connected) {
            ESP_LOGW(TAG, "Wi-Fi обірвався (причина %d)", d->reason);
            retry_ms = RETRY_MIN_MS;
        } else {
            ESP_LOGW(TAG, "Не вдалося підключитися (причина %d), повтор через %d с", d->reason, retry_ms / 1000);
        }
        esp_timer_start_once(retry_timer, (uint64_t)retry_ms * 1000);
        retry_ms = retry_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : retry_ms * 2;
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        log_scan();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ip = data;
        ESP_LOGI(TAG, "Wi-Fi підключено, IP " IPSTR, IP2STR(&ip->ip_info.ip));
        if (!sntp_started) {
            sntp_started = true;
            esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            cfg.sync_cb = on_time_sync;
            esp_netif_sntp_init(&cfg);
        }
        retry_ms = RETRY_MIN_MS;
        xEventGroupSetBits(events, CONNECTED_BIT);
    }
}

esp_err_t net_start(const char *ssid, const char *password)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        return err;
    }
    events = xEventGroupCreate();
    const esp_timer_create_args_t timer = {.callback = retry_cb, .name = "wifi_retry"};
    ESP_ERROR_CHECK(esp_timer_create(&timer, &retry_timer));

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, ssid, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, password, sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    // Без енергозбереження: інакше відповідь Gemini приходить ривками.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "Підключаюся до «%s»", ssid);
    return ESP_OK;
}

bool net_connected(void)
{
    return events && (xEventGroupGetBits(events) & CONNECTED_BIT);
}

bool net_wait_connected(TickType_t timeout)
{
    return events && (xEventGroupWaitBits(events, CONNECTED_BIT, pdFALSE, pdTRUE, timeout) & CONNECTED_BIT);
}

int net_rssi(void)
{
    wifi_ap_record_t ap;
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

void net_set_timezone(const char *tz)
{
    setenv("TZ", tz, 1);
    tzset();
}

bool net_time_known(void)
{
    return time_known;
}

int net_local_minute(void)
{
    if (!time_known) {
        return -1;
    }
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    return local.tm_hour * 60 + local.tm_min;
}

# Каркас прошивки на ESP-IDF

Status: ready-for-agent
Blocked by: 01

Створити проєкт `firmware/`, у якому з'являтимуться всі наступні частини.

## Що зробити

- Проєкт ESP-IDF для `esp32s3`: `firmware/main/` і окремі компоненти в `firmware/components/` (аудіо, Live-клієнт, екран, Слово активації, Заготовлені фрази).
- `sdkconfig.defaults`: octal PSRAM 8 МБ, флеш 16 МБ, CPU 240 МГц.
- Таблиця розділів: два слоти під OTA (за ADR-0001) і розділ для Заготовлених фраз.
- Секрети: `firmware/main/secrets.h` із Wi-Fi та `GEMINI_API_KEY`, у `.gitignore`. Поруч у git лежить `secrets.example.h`.
- Системна інструкція `tools/llm-eval/system_prompt.md` вбудовується в прошивку під час збірки (`EMBED_TXTFILES`), щоб текст жив в одному місці.
- `firmware/README.md`: як зібрати й прошити.

## Готово, коли

- `idf.py build` проходить без попереджень про розділи та PSRAM;
- після прошивки в журналі видно вільну PSRAM і текст системної інструкції (перші 80 символів).

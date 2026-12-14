# Прошивка HomeVoice

ESP-IDF v6.1.1, плата ESP32-S3-DevKitC-1 N16R8 (16 МБ флешу, 8 МБ PSRAM). Чому без Arduino — [ADR-0001](../docs/adr/0001-esp-idf-without-arduino.md).

## Перший раз

```bash
cp main/secrets.example.h main/secrets.h    # і вписати Wi-Fi та ключ Gemini
```

`secrets.h` у `.gitignore`. Без нього прошивка теж збирається, але з порожніми значеннями з прикладу.

## Зібрати й прошити

```bash
source ~/.espressif/tools/activate_idf_v6.1.1.sh
cd firmware
idf.py build
idf.py -p /dev/cu.ВАШ_ПОРТ flash monitor      # вихід: Ctrl+]
```

Налаштування за замовчуванням лежать у `sdkconfig.defaults`, таблиця розділів — у `partitions.csv`. Після зміни `sdkconfig.defaults` видаліть `sdkconfig`, щоб він перегенерувався.

## Що вбудовано в прошивку

- `tools/llm-eval/system_prompt.md` — системна інструкція Alexa. Її ж перевіряють скрипти в `tools/llm-eval`.

## Розділи флешу

| Розділ | Розмір | Для чого |
| --- | --- | --- |
| `ota_0`, `ota_1` | по 4 МБ | прошивка (два слоти під майбутнє оновлення по Wi-Fi) |
| `model` | 3 МБ | моделі ESP-SR (Слово активації) |
| `storage` | ~4,9 МБ | запас |

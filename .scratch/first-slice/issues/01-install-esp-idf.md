# Встановити ESP-IDF і прошити плату тестовою прошивкою

Status: resolved

Потрібні ваш комп'ютер і плата ESP32-S3-DevKitC-1 N16R8, тому задача ручна.

## Що зробити

1. Встановити останню стабільну версію ESP-IDF за [офіційною інструкцією для macOS](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/index.html). Записати номер версії в коментар цієї задачі.
2. Підключити плату кабелем USB-C з передачею даних до порту, підписаного «USB» або «UART».
3. Зібрати й прошити приклад `hello_world` для `esp32s3`, відкрити монітор (`idf.py -p <порт> flash monitor`).

## Готово, коли

- у моніторі видно `Hello world!`;
- у журналі запуску видно 8 МБ PSRAM і 16 МБ флешу;
- у коментарі записано версію ESP-IDF і назву порту (`/dev/cu.usbmodem…`).

## Comments

**2026-12-14:** ESP-IDF v6.1.1 встановлено через EIM 0.23.4. Активація: `source ~/.espressif/tools/activate_idf_v6.1.1.sh`. `hello_world` для `esp32s3` збирається (`~/esp/hello_world`). Лишилося прошити плату, коли вона приїде, і записати назву порту.

**2026-12-16:** Плата приїхала. Порт: `/dev/cu.usbmodem5CF91743071` (роз'єм COM, міст «USB Single Serial»). Замість `hello_world` одразу прошито каркас з задачі 02 — він перевіряє те саме. Чип ESP32-S3 (QFN56) rev v0.2, у журналі запуску: `SPI Flash Size : 16MB`, `Found 8MB PSRAM device`, `SPI SRAM memory test OK`.

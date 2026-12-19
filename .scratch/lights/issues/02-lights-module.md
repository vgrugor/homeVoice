# Модуль lights у HomeVoice

Status: resolved
Blocked by: 01

## Що зробити

- `components/lights`: чистий модуль без заліза, як `components/weather`:
  - перевірка аргументів `get_lights` / `set_light` / `set_light_timer` і побудова шляху запиту (`/api/state`, `/api/light?zone=…&level=…`, `/api/timer?minutes=…`);
  - розбір відповіді плати (стан чи `{"error"}`) і побудова результату функції (`timer_remaining_s` → `timer_remaining_min`, `null` лишається `null`);
  - тести на комп'ютері з ASan/UBSan, фікстури — справжні відповіді плати.
  - одна таблиця Місць (`outdoor` → адреса, людські назви Зон), щоб друге Місце (`indoor`, шафа-купе) додавалося одним рядком.
- `main/lights_fetch.c`: HTTP-запит з тайм-аутом 3 с до `LIGHTS_OUTDOOR_URL` із `secrets.h`; `secrets.example.h` з прикладом.

## Готово, коли

- тести `components/lights/test/host` проходять;
- прошивка збирається; з тимчасового виклику на старті плата отримує стан вуличного Світильника (журнал).

## Comments

**2026-12-19:** Зроблено: `components/lights` (`lights_request` → шлях запиту чи текст помилки для моделі, `lights_result` → результат; Місця — enum `lights_place_t` + `PLACE_NAMES`, зараз лише `outdoor`); `main/lights_fetch.c` (`lights_fetch_call(name, args_json)` — усе разом для `run_tool()` у задачі 03; HTTP без TLS, тайм-аут 3 с, адреса з `LIGHTS_OUTDOOR_URL`, без адреси — `{"error":"світильник не налаштований"}`); `secrets.example.h`; рядок у `firmware/README.md`. `temperature_c` для моделі округлюється до 0,1 (spec.md оновлено). Тести `components/lights/test/host`: 56 перевірок, ASan/UBSan, проходять (спершу ASan спіймав use-after-free коду помилки з 400 — виправлено).

На платі тимчасовим викликом на старті (потім прибрано): `get_lights(outdoor)` → HTTP 200 за 351 мс, `{"levels":{"all":0,…},"timer_remaining_min":null,"temperature_c":-0.4}`; `set_light(zone: garage)` → помилка зони без запиту; `get_lights(indoor)` → «place — лише outdoor». Шлях «світильник не відповідає» на платі не перевіряли (лише в тестах) — лишається пунктом перевірки голосом у задачі 03.

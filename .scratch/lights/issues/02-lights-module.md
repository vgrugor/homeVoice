# Модуль lights у HomeVoice

Status: ready-for-agent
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

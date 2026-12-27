# HomeVoice

A Ukrainian-speaking home voice assistant on an ESP32-S3. Say **"Alexa"**, ask a question, and it answers out loud in a friendly, slightly sarcastic female voice while a small screen shows what it is doing and how it feels. Later versions add timers, alarms, the weather forecast, the outdoor lights, a joke when someone walks past, and a screen that dims at night. It needs no button and no server of your own.

> **Status:** the hardware is on its way. The screen UI, the Gemini Live protocol core and the conversation state machine are written and tested on a computer; audio, wake word and Wi-Fi are waiting for the board. See [Project status](#project-status).

## Screens

The face lives on a 1.8" 160×128 display. Seven emotions, chosen by the model through `show_emotion`:

| neutral | happy | sad | surprised |
| :---: | :---: | :---: | :---: |
| <img src="docs/images/screens/emotion-neutral.png" width="200" alt="Neutral face"> | <img src="docs/images/screens/emotion-happy.png" width="200" alt="Happy face"> | <img src="docs/images/screens/emotion-sad.png" width="200" alt="Sad face with a tear"> | <img src="docs/images/screens/emotion-surprised.png" width="200" alt="Surprised face"> |
| **thinking** | **sleepy** | **confused** | |
| <img src="docs/images/screens/emotion-thinking.png" width="200" alt="Thinking face"> | <img src="docs/images/screens/emotion-sleepy.png" width="200" alt="Sleepy face"> | <img src="docs/images/screens/emotion-confused.png" width="200" alt="Confused face"> | |

And three phases that show what the device is doing during a request (labels are in Ukrainian: *listening*, *thinking*, *speaking*):

| listening | thinking | speaking |
| :---: | :---: | :---: |
| <img src="docs/images/screens/phase-listening.png" width="200" alt="Listening: pulsing cyan frame"> | <img src="docs/images/screens/phase-thinking.png" width="200" alt="Thinking: three blinking dots"> | <img src="docs/images/screens/phase-speaking.png" width="200" alt="Speaking: moving mouth"> |

Timers, alarms and short text (the model calls `set_timer`, `set_alarm` and `show_text`): while idle, the nearest timer or alarm, a timer as a countdown and an alarm as its time of day; the label while one rings; and a short note on top for about 10 s:

| timer countdown | alarm | ringing | `show_text` |
| :---: | :---: | :---: | :---: |
| <img src="docs/images/screens/timer-countdown.png" width="200" alt="Idle face with a yellow countdown: чай 04:59"> | <img src="docs/images/screens/alarm-countdown.png" width="200" alt="Idle face with the alarm time in yellow: підйом 07:30"> | <img src="docs/images/screens/timer-ring.png" width="200" alt="Surprised face with the label Пельмені"> | <img src="docs/images/screens/show-text.png" width="200" alt="Speaking phase with 14 + 39 = 53 on top"> |

While a session is open (Alexa remembers the conversation), a thin cyan bar at the top shrinks over the 2 minutes until the device closes it:

| open session |
| :---: |
| <img src="docs/images/screens/session-bar.png" width="200" alt="Idle face with a cyan bar at the top, about 60 percent long"> |

The eyes blink, the listening frame pulses, the dots blink in turn and the mouth moves. These screenshots come from the [PC simulator](#screen-simulator), which runs the same UI code as the firmware.

## How it works

```mermaid
flowchart LR
    mic[INMP441 microphone] -->|16 kHz PCM| esp
    pir[PIR motion sensor] --> esp
    ldr[Light sensor] --> esp
    subgraph esp[ESP32-S3]
        wake["Wake word «Alexa»<br/>ESP-SR WakeNet, offline"]
        conv[Conversation state machine]
        live[Gemini Live client]
        ui[LVGL face and phases]
    end
    esp <-->|"WebSocket: audio in,<br/>voice + function calls out"| gemini[Google Gemini Live]
    esp -->|24 kHz PCM| amp[MAX98357A + speaker]
    esp -->|"HTTPS: forecast for home"| meteo[Open-Meteo]
    esp -->|"HTTP, home network"| lights[Outdoor lights board]
    esp -->|SPI| lcd[ST7735S display]
    esp -->|PWM| servo[SG90 servo: tilts the head]
```

1. The board listens for the wake word **"Alexa"** on its own, without the internet.
2. It says one of its pre-recorded cues (*«Слухаю»*, "I'm listening") and streams the microphone to **Gemini Live** over one WebSocket connection.
3. Gemini decides when the person has finished, so the device says *«Почула»* ("Got it") and shows *thinking*.
4. Gemini answers with a ready-made voice reply and, when needed, calls functions on the board: `show_emotion`, `show_text`, `set_timer`, `set_alarm`, `list_timers`, `cancel_timer`, `get_time`, `get_power`, `get_weather`, `get_lights`, `set_light`, `set_light_timer`. The reply plays while it is still arriving.
5. The connection stays open as a **session** for about two minutes, so follow-up questions keep their context.

For `get_weather` the board itself fetches the forecast for home (now, today, tomorrow and the day after) from [Open-Meteo](https://open-meteo.com), which is free and needs no key, and keeps it for 30 minutes. Gemini's own Google Search grounding is not an option: on the free tier, enabling it makes the server close every session with a quota error.

The outdoor lights are three lanterns (over the garage, over the table, by the pull-up bar) on a separate ESP8266 board running [TemperatureHttpClientAndLight](https://github.com/vgrugor/TemperatureHttpClientAndLight). For `get_lights`, `set_light` and `set_light_timer` the board makes a plain HTTP request to that board's API on the home network (`LIGHTS_OUTDOOR_URL` in `secrets.h`); the same board's sensor answers "how cold is it outside right now".

Error cases have their own pre-recorded phrases: "didn't catch that", "no connection", and "I'm tired, try later" when the quota runs out. If the main model is overloaded before the person starts speaking, the device quietly switches to a fallback model with the same voice.

Why one Gemini Live connection instead of separate speech-to-text, LLM and text-to-speech services: see [ADR-0002](docs/adr/0002-gemini-live-single-voice-pipeline.md). Why plain ESP-IDF with LVGL and no Arduino: [ADR-0001](docs/adr/0001-esp-idf-without-arduino.md).

## Hardware

| Part | Purpose |
| --- | --- |
| ESP32-S3-DevKitC-1 **N16R8** (16 MB flash, 8 MB PSRAM) | everything, wake word |
| INMP441 I2S microphone | voice input |
| MAX98357A I2S amplifier | audio output |
| Speaker, 4 Ω 3 W, 52 mm (for a weaker one, lower the volume cap in firmware) | voice |
| 1.8" ST7735S SPI display, 128×160 | face, phases, short text |
| HC-SR501 PIR sensor | motion |
| Photoresistor GL5528 + 10 kΩ resistor | ambient light |
| PNP transistor 2N2907 + 1 kΩ and 10 kΩ resistors | screen brightness; **not on the breadboard yet, add when soldering the board** |
| 470–1000 µF capacitor (amp power), USB-C data cable | |
| Servo SG90 + 10 kΩ resistor + its own 470–1000 µF capacitor | tilts the head (the whole enclosure); **not on the breadboard yet** |
| Optional: LX-2BUPS board (the 5 V version) with 2×18650, 5 V 3 A adapter, 1000 µF capacitor (10 V or more) | work through power cuts |
| Optional: PC817C optocoupler + 1 kΩ and 4.7 kΩ resistors | tells the board that mains power is gone |

### Wiring

![Wiring diagram](docs/images/wiring.svg)

| Module | Module pin | ESP32-S3 |
| --- | --- | --- |
| Microphone INMP441 | SCK / WS / SD | GPIO4 / GPIO5 / GPIO6 |
| | L/R | GND (left channel) |
| | VDD / GND | 3V3 / GND |
| Amplifier MAX98357A | BCLK / LRC / DIN | GPIO15 / GPIO16 / GPIO7 |
| | VIN / GND | 5V / GND |
| | GAIN | VIN (6 dB gain) |
| Display ST7735S | SCK / SDA / CS / DC / RESET | GPIO12 / GPIO11 / GPIO10 / GPIO9 / GPIO8 |
| | VCC / GND | 5V (the module has its own 3.3 V regulator) / GND |
| | LED | collector of the PNP transistor (see below); without the transistor, 3V3 |
| Backlight transistor 2N2907 (PNP) | emitter | 3V3 |
| | base | GPIO2 through 1 kΩ, and 3V3 through 10 kΩ |
| | collector | display LED |
| PIR HC-SR501 | OUT | GPIO14 |
| | VCC / GND | 5V (it needs 4.5–20 V; 3V3 is not enough) / GND |
| Light sensor | divider midpoint (3V3 → photoresistor → midpoint → 10 kΩ → GND) | GPIO1 (ADC1) |
| Servo SG90 | signal (orange) | GPIO21, and 10 kΩ to GND |
| | red / brown | 5V (never 3V3) / GND, with 470–1000 µF across them near the servo |
| Mains sensor PC817C (optional) | 1 anode / 2 cathode | UPS input +5V through 1 kΩ / UPS GND |
| | 3 emitter / 4 collector | GND / GPIO13, and 3V3 through 4.7 kΩ |

Set the HC-SR501 jumper to **L** and turn its **Time** potentiometer to the minimum. The firmware reacts when OUT goes from low to high, so while OUT stays high it misses new movement: in **H** mode every movement prolongs the signal, and at the maximum Time setting it lasts for minutes. Follow the pin labels on the sensor board (they may be under the lens), since the pin order varies, and give it about a minute to warm up after power-on.

The transistor lets the firmware dim the screen in the dark: the LED pin is the plus of the backlight and may draw more current than a GPIO can safely give. A low level on GPIO2 turns the backlight on; the 10 kΩ resistor keeps it off until the firmware starts. Check the transistor's pinout in its datasheet, since it varies between manufacturers. An NPN transistor such as the 2N2222 does not fit this circuit. **The breadboard build has no transistor yet**: LED goes straight to 3V3 and the screen stays at full brightness. Never connect LED to 3V3 and to the transistor at the same time, or dimming will not work.

The servo raises the head for a conversation, a ringing timer, a joke or a notice, keeps it level when idle and lowers it when Alexa sleeps. The motion sensor is ignored while the head moves and for 3 s after, because it sees its own movement. If the head turns the wrong way or is not level, change `SERVO_DIRECTION` and `SERVO_CENTER_US` in `firmware/components/servo/servo.c`. Without the servo everything else works the same.

The speaker connects to the amplifier's `+` and `−` outputs; put the capacitor across the amplifier's VIN and GND.

On clone boards with USB ports labelled **COM** and **USB** (YD-ESP32-S3), the `5V` pin is not powered from USB until the **IN-OUT** solder pads next to the connectors are bridged. Without that the amplifier stays silent and the motion sensor has no power. Once bridged, never feed the `5V` pin from another supply while USB is connected. Powering the device from the UPS needs the opposite: these pads open (see below).

**Perfboard.** Layout for an 18×24-hole board (2.54 mm pitch) with solder-bridge traces. The resistors, Q1 and the optocoupler sit under the ESP32, which goes into sockets. C1 serves the amplifier; C2 serves both the UPS input and the servo. Holes are named by column and row, for example `5-V`.

Component side, top view:

![Perfboard layout, component side](docs/images/perfboard-top.svg)

Solder side, mirrored as you see it with the board flipped left to right:

![Perfboard layout, solder side](docs/images/perfboard-bottom.svg)

**Backup power (optional).** The LX-2BUPS is mounted inside the enclosure, separately from the perfboard, and feeds the 5 V rail of the perfboard: the ESP32's `5V` pin, the amplifier, the servo and the other 5 V modules each take power from that rail. **Remove the solder from the IN-OUT pads before the first power-up.** Put the 1000 µF capacitor across 5V and GND where the wires enter the perfboard; solder short 0.5 mm² wires straight into the perfboard and check the polarity with a multimeter first, since nothing protects the modules from reversed polarity. Leave ventilation holes near it, since it warms up while charging, and keep the cells removable. The LX-2BUPS is also sold in 9 V and 12 V versions, so measure the output before connecting it.

Then measure, one supply at a time: with only USB connected the `5V` pin reads about 0 V; with only the UPS connected the `3V3` pin reads 3.3 V and VBUS on the USB connectors about 0 V. Until both checks pass, never connect the UPS and a computer together. After that you can flash with the UPS connected; on USB alone the display, amplifier, motion sensor and servo have no power.

The UPS has no mains signal of its own: the optocoupler watches its **input** through two more thin wires; the 1 kΩ resistor is on the perfboard. A low level on GPIO13 means mains is present; when it is gone for 3 s, a battery icon appears on the screen, and after 40 s Alexa says so, except in quiet hours (Gemini writes the phrase; a recorded one plays if Gemini cannot be reached). She also says when it is back, and answers questions such as "is there power?" or "how long was it out?". Without the sensor nothing changes: the firmware pulls GPIO13 low. Whether the UPS switches over without resetting the board is not checked yet.

## Repository layout

| Path | What is there |
| --- | --- |
| `firmware/` | ESP-IDF project for the ESP32-S3 ([README](firmware/README.md)) |
| `firmware/components/ui` | the face, emotions and phases on LVGL; no hardware code |
| `firmware/components/display` | ST7735S driver through `esp_lcd` and the LVGL task |
| `firmware/components/live` | Gemini Live protocol core: builds messages, turns server messages into events |
| `firmware/components/conversation` | state machine for a request and a session: cues, timeouts, errors, fallback model |
| `firmware/assets` | pre-recorded phrases (24 kHz PCM) and the Montserrat font |
| `tools/display-sim` | the same UI in an SDL2 window on a computer |
| `tools/llm-eval` | system prompt, model comparison and Gemini Live test scripts |
| `tools/phrases` | generates the pre-recorded phrases in the assistant's voice |
| `GLOSSARY.md`, `docs/adr` | domain terms and architecture decisions |
| `.scratch/first-slice` | spec and issues for the first working version |

## Getting started

### Firmware

You need [ESP-IDF v6.1.1](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/index.html) (installed with Espressif's EIM) and a Google Gemini API key from [AI Studio](https://aistudio.google.com/apikey).

```bash
cp firmware/main/secrets.example.h firmware/main/secrets.h   # Wi-Fi, GEMINI_API_KEY and home coordinates for the forecast; git-ignored
source ~/.espressif/tools/activate_idf_v6.1.1.sh
unset IDF_COMPONENT_LOCAL_STORAGE_URL    # lets the component manager download LVGL and cJSON
cd firmware
idf.py build
idf.py -p /dev/cu.YOUR_PORT flash monitor
```

For now the firmware checks the hardware, initialises the display and cycles through the screens.

### Screen simulator

```bash
cd tools/display-sim
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --target display_sim
./build/display_sim                  # window, emotions and phases every two seconds
./build/display_sim --shots shots    # screenshots without a window
```

Needs SDL2 (`brew install sdl2`) and one firmware build first, so that LVGL is downloaded.

### Tests on a computer

The protocol core is tested by replaying real Gemini Live sessions; the state machine by scenarios on a fake clock. Both run with AddressSanitizer and UBSan.

```bash
cd firmware/components/live/test/host && cmake -S . -B build && cmake --build build && ./build/test_live
cd firmware/components/conversation/test/host && cmake -S . -B build && cmake --build build && ./build/test_conversation
cd firmware/components/ambient/test/host && cmake -S . -B build && cmake --build build && ./build/test_ambient
cd firmware/components/head/test/host && cmake -S . -B build && cmake --build build && ./build/test_head
cd firmware/components/weather/test/host && cmake -S . -B build && cmake --build build && ./build/test_weather
```

### Trying the voice without hardware

`tools/llm-eval/live_eval.py` sends recorded Ukrainian questions to Gemini Live exactly as the board will, and saves the spoken replies as WAV files. See [tools/llm-eval/README.md](tools/llm-eval/README.md).

To talk to Alexa live, run `tools/llm-eval/chat.py`. You type a question, and she answers in text and out loud through the Mac speaker, with the same model, voice, system prompt and functions as the firmware. Timers and alarms are simulated, so setting, listing and cancelling them works across the conversation. The weather forecast is a fixed made-up one, not the real weather. The whole chat is one Session, so she remembers what was said. `/motion` simulates the motion sensor in its own short Session, as on the device, `/new` starts a new Session and `/exit` quits.

```sh
cd tools/llm-eval
.venv/bin/python chat.py
```

## Project status

| Part | State |
| --- | --- |
| Screen: emotions and phases | done, checked on the board |
| Pre-recorded phrases in the assistant's voice | done |
| Gemini Live protocol core | done, tested on recorded sessions |
| Conversation and session state machine | done, tested |
| Microphone and speaker (I2S) | done, checked on the board |
| Wake word "Alexa" (ESP-SR WakeNet10) | works on the board; false-trigger check pending |
| Wi-Fi and WebSocket to Gemini Live | works on the board in a test mode; needs a strong Wi-Fi signal |
| Putting it together: the first working version | done: wake word → question → spoken reply, session memory between questions |
| Timers: set, list and cancel by voice, ringing with a spoken announcement, countdown on screen | done (second slice) |
| Motion jokes and quiet hours (23:00–08:00, NTP time) | done, checked on the board with the HC-SR501; the BOOT button also counts as motion |
| Alarms: set by voice for a time of day, ring five times, shown on screen, survive a reboot | done (fourth slice) |
| Weather: forecast for home from Open-Meteo for now, today, tomorrow and the day after, short summary on screen | done (fifth slice) |
| Light sensor: jokes at night while the light is on, a sleeping face in the dark | works on the board: sleeps in the dark, awake with a lamp on; night jokes not yet checked |
| Backup power: battery icon, spoken notices when mains goes out and comes back, answers about power, last outage kept across reboots | firmware part checked on the board with a simulated outage; the UPS and the sensor are not connected yet |
| Moving head: up for a conversation, level when idle, down when asleep | firmware done (servo on GPIO21); the servo and the enclosure are not built yet |
| Screen brightness by room light | firmware done (PWM on GPIO2); needs a transistor in the backlight line, until then the screen stays at full brightness |

## Privacy

On Google's free tier, the Gemini API may use submitted requests and responses, voice included, to improve Google's products, and human reviewers may read them. The paid tier does not. The project currently runs on the free tier, so don't say anything private near the device while it is listening. The API key is compiled into the firmware, so anyone with physical access to the board can extract it. For the forecast, the board sends the home coordinates from `secrets.h` to Open-Meteo, at most once every 30 minutes and only when someone asks about the weather; set them to your district rather than your door if that matters to you.

## Credits

- [LVGL](https://lvgl.io) (MIT) for graphics, [cJSON](https://github.com/DaveGamble/cJSON) (MIT) for JSON, [ESP-SR](https://github.com/espressif/esp-sr) for the wake word.
- [Montserrat](https://github.com/JulietaUla/Montserrat) font (SIL Open Font License, see `firmware/assets/fonts/OFL.txt`).
- Voice, speech understanding and replies by Google Gemini Live; pre-recorded phrases by Gemini TTS, voice *Zephyr*.

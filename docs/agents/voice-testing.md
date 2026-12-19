# Talking to the board yourself

The Mac's speaker can talk to the board: macOS `say` speaks the wake word and a Ukrainian request, and the serial log shows what the assistant heard, which functions it called and what it answered. Use it to check any change on the real board end to end — conversation, replies, function calls, the screen, sound — without asking the person to speak.

## Steps

1. **Build and flash** the change (`flashing.md`), in the ESP-IDF environment with a free port (`flashing.md` steps 1–2). The board sits next to the Mac, the Mac's sound is on.

2. **Talk.** One argument per request; each gets its own Session:

   ```bash
   python tools/voice-check/talk.py --boot --log <scratchpad>/voice.log "Скільки зараз часу?" "Покажи, що ти здивована"
   ```

   For each request the script has Samantha (English) say «Alexa» — the wake word model is English — waits for `Почуто «Alexa»`, has Lesya (Ukrainian) say the request, and prints the relevant log lines for `--wait` seconds (default 30). Requests are spaced by `--gap` (default 20 s) so the previous Session closes first. `--boot` resets the board and waits for the clock before the first request; leave it out to talk to the board as it runs. Pick requests that exercise exactly what the change touches; to load the board during a reply, ask for something long in the same request («…, а потім розкажи довгу казку»).

3. **Judge by the log**, line by line against what the change should do:

   | Line | Means |
   | --- | --- |
   | `Почула: …` | what speech recognition heard |
   | `Функція name({...})`, `→ {...}` | a function call with its arguments, and its result |
   | `Каже: …` | the spoken reply, in pieces |
   | `Перший звук Відповіді через N мс` | reply latency after the end of the request |
   | `E (…)`, `Guru Meditation` | errors and crashes |

   The script prints these and a few feature lines; the full log, with your change's own log lines, is in the `--log` file. Done when every behaviour the change touches shows up in the log as expected.

4. **Leave the board as you found it.** Whatever the test stored on the board stays there after you leave: undo it by voice and confirm with a `--boot` run. Today that is alarms (`set_alarm`): they live in NVS and will ring later. Before the test, `--boot` prints `У NVS N Будильник(и)` (no line means none); after it, remove each alarm you set by its time («Видали будильник на сьому») and boot again until the count is back. Timers live in RAM and go away with the reboot.

## Gotchas

- **Misheard request** (`Почула:` is far off, e.g. «Скасуй» → «Scafos y cebollas»): repeat it slower with `--rate 150`, or rephrase.
- **`wake word not heard`**: the board was still in a Session (raise `--gap`), or the speaker is too quiet.
- **The model answers its own way**: the reply text and the exact function arguments vary between runs, so judge the behaviour (which function, which effect), not the wording.

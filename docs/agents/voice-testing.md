# Talking to the board yourself

The Mac's speaker can talk to the board: macOS `say` speaks the wake word and a Ukrainian request, and the serial log shows what the assistant heard, which functions it called and what it answered. Use it to check a change on the real board end to end — timers, alarms, function calls, replies — without asking the person to speak.

Build and flash first (`flashing.md`). The board sits next to the Mac, the Mac's sound is on.

## Steps

1. **Environment and port**, as in `flashing.md` steps 1–2: the script needs the ESP-IDF Python (pyserial) and a free port.

2. **Note the starting state.** Boot once and read the `У NVS N Будильник(и)` line (absent means none):

   ```bash
   python tools/voice-check/talk.py --boot
   ```

   Done when it prints `Готова`. The number of stored alarms is what must be left at the end.

3. **Talk.** One argument per request; each gets its own Session:

   ```bash
   python tools/voice-check/talk.py --log <scratchpad>/voice.log "Постав будильник на сьому ранку і розкажи казку" "Скільки зараз часу?"
   ```

   For each request the script has Samantha (English) say «Alexa» — the wake word model is English — waits for `Почуто «Alexa»`, has Lesya (Ukrainian) say the request, and prints the relevant log lines for `--wait` seconds (default 30). Requests are spaced by `--gap` (default 20 s) so the previous Session closes first. `--boot` resets the board and waits for the clock before the first request.

4. **Judge by the log**, line by line against what the change should do:

   | Line | Means |
   | --- | --- |
   | `Почула: …` | what speech recognition heard |
   | `Функція name({...})` | a function call with its arguments |
   | `Каже: …` | the spoken reply, in pieces |
   | `live_tts: Озвучено` / `Не вдалося озвучити` | an Announcement synthesized / fell back |
   | `Дзвінок таймера «…»` | a Timer or Alarm rings |
   | `E (…)`, `Guru Meditation` | errors and crashes |

   Done when every behaviour the change touches shows up in the log as expected; the full log is in the `--log` file.

5. **Clean up.** Alarms are kept in NVS and will ring later, so remove every alarm you set by voice: by its time («Видали будильник на сьому»), or «Скасуй усі будильники» when step 2 found none. Check for `Функція cancel_timer`, then boot again (step 2). Done when `У NVS` shows the number from step 2. Timers live in RAM and go away with the reboot.

## Gotchas

- **Misheard request** (`Почула:` is far off, e.g. «Скасуй» → «Scafos y cebollas»): repeat it slower with `--rate 150`, or rephrase.
- **`wake word not heard`**: the board was still in a Session (raise `--gap`), or the speaker is too quiet.
- To test speech during a reply, ask for something long in the same request: «…, а потім розкажи довгу казку».

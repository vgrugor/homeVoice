# Building, flashing and reading the board

Board: ESP32-S3 N16R8, a YD-ESP32-S3 clone, on the Mac via the USB-C port labelled **COM**. Project: `firmware/` (ESP-IDF v6.1.1, no Arduino). How the firmware is laid out: `firmware/README.md`.

## Steps

1. **Environment**, in every new shell:

   ```bash
   source ~/.espressif/tools/activate_idf_v6.1.1.sh
   unset IDF_COMPONENT_LOCAL_STORAGE_URL
   cd firmware
   ```

   The `unset` is required: the installer points the component manager at a local folder, and LVGL, ESP-SR and the WebSocket client then fail to resolve.

2. **Port**: `ls /dev/cu.usbmodem*` (usually `/dev/cu.usbmodem5CF91743071`). Only one process can hold it, so check `lsof <port>` first. A holder named `esp_idf_monitor` or Python is almost always the person's own monitor in a terminal tab: ask them to close it with Ctrl+], and leave their process running. Your own background log reader holds it too; wait for it to finish.

3. **Build**: `idf.py build`. Done when it prints the `homevoice.bin binary size` line with no compiler warnings from our code. CMake `component_validation` warnings about `wpa_supplicant` / `esp_wifi` come from ESP-IDF itself. After editing `sdkconfig.defaults`, `rm sdkconfig` first so it regenerates.

4. **Flash**:
   - code only → `idf.py -p <port> app-flash` (fast);
   - partition table, WakeNet model, a new component, or the first flash → `idf.py -p <port> flash`.

   Done at `Hard resetting via RTS pin...`; the board restarts by itself.

5. **Read the log** with a script, since `idf.py monitor` is interactive:

   ```bash
   python - <<'EOF'
   import serial, time, re
   s = serial.Serial("/dev/cu.usbmodem5CF91743071", 115200, timeout=0.3)
   s.dtr = False; s.rts = True; time.sleep(0.1); s.rts = False   # resets the board; drop to attach without a reset
   end = time.time() + 15; buf = b""
   while time.time() < end: buf += s.read(4096)
   print(re.sub(r"\x1b\[[0-9;]*m", "", buf.decode("utf-8", "replace")))
   EOF
   ```

   `pyserial` comes with the ESP-IDF Python environment from step 1. While the person talks to the device, run it in the background for 2–5 minutes and read the file afterwards. A healthy boot logs `Wi-Fi підключено`, `Час синхронізовано` and `app: Готова`.

## Boundaries

- `idf.py reconfigure` and new dependencies download from the component registry: ask the person first.
- `firmware/main/secrets.h` (Wi-Fi and the Gemini key) and `tools/llm-eval/.env` stay out of git, chat and logs you quote. Without `secrets.h` the build falls back to `secrets.example.h` and never joins a network.
- BOOT (GPIO0) pressed while the board runs counts as motion, like the HC-SR501 sensor on GPIO14; held during a reset it enters the bootloader.

- With the backup power board (LX-2BUPS): it feeds the ESP32's `5V` pin, with the IN-OUT solder pads open. Connect it and the Mac at the same time only if the person confirms that the pads are open and both isolation checks passed (`.scratch/backup-power/issues/01-ups-hardware.md`); otherwise the UPS must be off first: its wires are soldered to the perfboard, so ask the person to unplug the adapter and take the cells out. With the UPS running, leave its adapter in the socket: the mains sensor then keeps reading "mains present".
- With the IN-OUT pads open, USB alone powers only the ESP32 and the 3V3 parts: a dark display, no sound, no motion sensor and no servo mean the UPS is off, not a firmware fault. Flashing and the serial log still work.
- To fake a power cut without the UPS, join GPIO13 to 3V3 with a jumper: `Мережа: немає` after 3 s, `Відключення почалося` after 40 s. An outage longer than that stays in NVS as the last one.

## Symptoms

| Log or error | Cause | Fix |
| --- | --- | --- |
| `Could not exclusively lock port` | a monitor holds the port | step 2 |
| `port doesn't exist` | board unplugged or a charge-only cable | check the cable and the COM port |
| LVGL / esp-sr not found | `unset` skipped | step 1 |
| `Guru Meditation` + `Backtrace:` | crash | `xtensa-esp32s3-elf-addr2line -pfiaC -e build/homevoice.elf <addresses>` |
| `net: Не вдалося підключитися (причина 201)`, `Видно мереж: 0` | weak Wi-Fi at the router (about −75 dBm) | phone hotspot nearby, or move closer |

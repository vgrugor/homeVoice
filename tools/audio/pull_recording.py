#!/usr/bin/env python3
"""Перезапускає плату, показує журнал тесту звуку й зберігає запис мікрофона у WAV.

Прошивка в тестовому режимі (задача 03) після запису друкує його base64-рядками між
мітками AUDIO_DUMP_BEGIN і AUDIO_DUMP_END. Цей скрипт їх ловить.

Потрібен pyserial: він є в Python-оточенні ESP-IDF.

    source ~/.espressif/tools/activate_idf_v6.1.1.sh
    python tools/audio/pull_recording.py --port /dev/cu.usbmodem5CF91743071 --out mic.wav
"""
import argparse
import array
import base64
import math
import re
import sys
import time
import wave

import serial

ANSI = re.compile(r"\x1b\[[0-9;]*m")
B64 = re.compile(r"[A-Za-z0-9+/]+=*")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True)
    ap.add_argument("--out", default="mic.wav")
    ap.add_argument("--timeout", type=float, default=60, help="скільки секунд чекати запис")
    ap.add_argument("--no-reset", action="store_true", help="не перезапускати плату")
    args = ap.parse_args()

    s = serial.Serial(args.port, 115200, timeout=0.5)
    if not args.no_reset:
        s.dtr = False
        s.rts = True
        time.sleep(0.1)
        s.rts = False

    rate, chunks, dumping = 16000, [], False
    deadline = time.time() + args.timeout
    pending = b""
    while time.time() < deadline:
        pending += s.readline()
        if not pending.endswith(b"\n"):
            continue  # readline повернувся за таймаутом посеред рядка — дочитуємо
        line = ANSI.sub("", pending.decode("utf-8", "replace")).strip()
        pending = b""
        if not line:
            continue
        if line.startswith("AUDIO_DUMP_BEGIN"):
            m = re.search(r"rate=(\d+)", line)
            rate = int(m.group(1)) if m else rate
            dumping = True
            print("… отримую запис")
        elif line == "AUDIO_DUMP_END":
            break
        elif dumping:
            if B64.fullmatch(line) and len(line) % 4 == 0:
                chunks.append(base64.b64decode(line))
            else:
                print(f"! пропущено рядок посеред запису: {line[:80]}")
        elif "homevoice" in line or "audio" in line or line.startswith("E ("):
            print(line)
    else:
        print("Запису не дочекався. Чи прошита тестова прошивка?", file=sys.stderr)
        return 1

    pcm = b"".join(chunks)
    with wave.open(args.out, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)
    a = array.array("h", pcm)
    peak = max(abs(v) for v in a) if a else 0
    rms = math.sqrt(sum(v * v for v in a) / len(a)) if a else 0
    print(f"Збережено {args.out}: {len(a) / rate:.1f} с, пік {peak} ({peak * 100 / 32767:.0f}% шкали), RMS {rms:.0f}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

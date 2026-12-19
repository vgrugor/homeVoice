#!/usr/bin/env python3
"""Talk to the board through the Mac speaker and print what it heard, called and said.

Run from the ESP-IDF environment (it has pyserial):

    python tools/voice-check/talk.py "Скільки зараз часу?"
    python tools/voice-check/talk.py --boot "Покажи, що ти здивована" "Постав таймер на дві хвилини"

Each request: Samantha says "Alexa", Lesya says the request, then the serial log is read for
--wait seconds. The whole log goes to --log; the relevant lines are printed.
"""
import argparse
import re
import subprocess
import sys
import time

import serial

PORT = "/dev/cu.usbmodem5CF91743071"
KEEP = re.compile(
    r"Почуто «Alexa»|Почула:|Функція|  → |Каже:|Перший звук|Готова|Guru|^E \(|^W \(|"
    r"Озвучено|Не вдалося|У NVS|Відновлено|Відкидаю|Дзвінок"  # Timers and Alarms
)
ANSI = re.compile(r"\x1b\[[0-9;]*m")


class Board:
    def __init__(self, port, log_path):
        self.ser = serial.Serial(port, 115200, timeout=0.2)
        self.log = open(log_path, "w", encoding="utf-8")
        self.partial = b""

    def reset(self):
        self.ser.dtr = False
        self.ser.rts = True
        time.sleep(0.1)
        self.ser.rts = False

    def read_for(self, seconds, until=None):
        """Read lines for `seconds`, or until a line matches `until`. Returns the lines read."""
        lines = []
        end = time.time() + seconds
        while time.time() < end:
            chunk = self.ser.read(4096)
            if not chunk:
                continue
            # Decode whole lines only: a chunk can end in the middle of a Cyrillic letter.
            *done, self.partial = (self.partial + chunk).split(b"\n")
            for raw in done:
                line = ANSI.sub("", raw.decode("utf-8", "replace")).rstrip("\r")
                self.log.write(line + "\n")
                lines.append(line)
                if KEEP.search(line):
                    print("  " + line, flush=True)
                if until and re.search(until, line):
                    self.log.flush()
                    return lines
        self.log.flush()
        return lines


def say(voice, text, rate=None):
    cmd = ["say", "-v", voice] + (["-r", str(rate)] if rate else []) + [text]
    subprocess.run(cmd, check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("requests", nargs="*", help="Ukrainian requests, spoken one per Session")
    ap.add_argument("--boot", action="store_true", help="reset the board and wait for the clock first")
    ap.add_argument("--wait", type=float, default=30, help="seconds to listen after each request")
    ap.add_argument("--gap", type=float, default=20, help="extra seconds between requests (Session closes)")
    ap.add_argument("--rate", type=int, help="Lesya's speech rate in words per minute (slower: 150)")
    ap.add_argument("--log", default="/tmp/homevoice-voice-check.log", help="full serial log")
    ap.add_argument("--port", default=PORT)
    args = ap.parse_args()

    board = Board(args.port, args.log)
    if args.boot:
        print("Boot:", flush=True)
        board.reset()
        if not any("Час синхронізовано" in l for l in board.read_for(40, until="Час синхронізовано")):
            sys.exit("The board did not sync its clock in 40 s: check Wi-Fi in the log " + args.log)
        board.read_for(3)  # NVS alarms restore right after the clock

    for i, request in enumerate(args.requests):
        if i:
            board.read_for(args.gap)
        print(f"> {request}", flush=True)
        say("Samantha", "Alexa")
        heard = board.read_for(3, until="Почуто «Alexa»")
        if not any("Почуто «Alexa»" in l for l in heard):
            print("  (wake word not heard: the board is still in a Session, or the speaker is too quiet)")
        time.sleep(1.0)
        say("Lesya", request, args.rate)
        board.read_for(args.wait)
    print(f"Full log: {args.log}")


if __name__ == "__main__":
    main()

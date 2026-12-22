#!/usr/bin/env python3
"""Жива розмова з Alexa на комп'ютері: ти пишеш, вона відповідає голосом.

Та сама модель, голос, системна інструкція й функції, що й у прошивці. Замість
мікрофона — текст із клавіатури, замість динаміка плати — динамік Mac (afplay).
Таймери й будильники імітуються тут же, тож «постав», «які є», «скасуй» працюють узгоджено.
Прогноз погоди — вигаданий (eval.FAKE_WEATHER), не справжній; Світильник надворі теж (eval.FAKE_LIGHTS).
Це одна Сесія: Alexa пам'ятає попередні запитання, поки ти не вийдеш.

    .venv/bin/python chat.py
    .venv/bin/python chat.py --mute            # лише текст, без звуку

Команди: /motion — подія датчика руху, /new — нова Сесія, /exit або Ctrl+D.

/motion, як і на пристрої, іде в окрему коротку Сесію: поточна розмова її не бачить
і про неї не дізнається.
Ключ: GEMINI_API_KEY у .env.
"""

import argparse
import asyncio
import base64
import datetime as dt
import json
import re
import subprocess
import sys
import tempfile
import time
import wave
from pathlib import Path

import websockets

import live_eval as le

HERE = Path(__file__).resolve().parent
MOTION_EVENT = "[подія: рух]"


def next_local(hhmm: str):
    """«ГГ:ХХ» → найближчий такий момент місцевого часу (як на платі), або None."""
    m = re.fullmatch(r"(\d{1,2}):(\d{2})", str(hhmm or "").strip())
    if not m or int(m[1]) > 23 or int(m[2]) > 59:
        return None
    now = dt.datetime.now().astimezone()
    at = now.replace(hour=int(m[1]), minute=int(m[2]), second=0, microsecond=0)
    if at <= now:
        at += dt.timedelta(days=1)
    return at


def describe_alarm(at: dt.datetime) -> dict:
    today = dt.datetime.now().astimezone().date()
    return {"at": at.strftime("%H:%M"), "day": "сьогодні" if at.date() == today else "завтра"}


class Board:
    """Імітація плати: таймери, будильники, екран. Відповіді — як у firmware/main/app.c."""

    def __init__(self):
        self.timers = {}
        self.alarms = {}
        self.next_id = 1
        self.lights = json.loads(json.dumps(le.ev.FAKE_LIGHTS))   # світло пам'ятає зміни в Сесії

    def call(self, name: str, args: dict):
        if name == "set_alarm":
            at = next_local(args.get("time"))
            if at is None:
                return {"error": "час у форматі ГГ:ХХ"}
            if len(self.alarms) >= 5:
                return {"error": "вже 5 будильників"}
            aid = self.next_id
            self.next_id += 1
            self.alarms[aid] = {"label": args.get("label", ""), "at": at,
                                "announcement": args.get("announcement", "")}
            return {"id": aid, **describe_alarm(at)}
        if name == "set_timer":
            if len(self.timers) >= 5:
                return {"error": "вже 5 таймерів"}
            tid = self.next_id
            self.next_id += 1
            self.timers[tid] = {"label": args.get("label", ""), "end": time.time() + float(args.get("seconds", 0)),
                                "announcement": args.get("announcement", "")}
            return {"id": tid}
        if name == "list_timers":
            now = time.time()
            return {"timers": [{"id": i, "label": t["label"], "remaining_seconds": max(0, round(t["end"] - now))}
                               for i, t in sorted(self.timers.items(), key=lambda kv: kv[1]["end"])],
                    "alarms": [{"id": i, "label": a["label"], **describe_alarm(a["at"])}
                               for i, a in sorted(self.alarms.items(), key=lambda kv: kv[1]["at"])]}
        if name == "cancel_timer":
            tid = args.get("id")
            if self.timers.pop(tid, None) or self.alarms.pop(tid, None):
                return {"result": "ok"}
            return {"error": "немає таймера чи будильника з таким id"}
        if name == "get_time":
            return le.ev.local_time()
        if name in ("get_weather", "get_power"):
            return le.ev.fake_tool(name, args)   # вигадані прогноз і Мережа, а не справжні
        if name in ("get_lights", "set_light", "set_light_timer"):
            return le.ev.fake_lights(name, args, self.lights)   # вигаданий Світильник
        return {"ok": True}

    @staticmethod
    def describe(name: str, args: dict) -> str:
        if name == "show_emotion":
            return f"[обличчя: {args.get('name')}]"
        if name == "show_text":
            return f"[екран: {args.get('text')}]"
        if name == "set_timer":
            return (f"[таймер «{args.get('label')}» на {args.get('seconds')} с; "
                    f"оголошення: «{args.get('announcement')}»]")
        if name == "set_alarm":
            return (f"[будильник «{args.get('label')}» на {args.get('time')}; "
                    f"оголошення: «{args.get('announcement')}»]")
        return f"[{name}({json.dumps(args, ensure_ascii=False)})]"


def setup_message(model: str, prompt: str) -> dict:
    return {
        "model": f"models/{model}",
        "generationConfig": {"responseModalities": ["AUDIO"], "speechConfig": {
            "voiceConfig": {"prebuiltVoiceConfig": {"voiceName": "Zephyr"}}, "languageCode": "uk-UA"}},
        "systemInstruction": {"parts": [{"text": prompt}]},
        "tools": le.gemini_tools(),
        "outputAudioTranscription": {},
    }


def play(pcm: bytes) -> None:
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as f:
        path = f.name
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(le.OUT_RATE)
        w.writeframes(pcm)
    subprocess.run(["afplay", path], check=False)
    Path(path).unlink(missing_ok=True)


async def ask(ws, board: Board, text: str) -> tuple:
    """Шле одне Звернення текстом і чекає кінця Відповіді. Повертає (сказала, звук)."""
    await ws.send(json.dumps({"realtimeInput": {"text": text}}))
    said, audio, tool_pending = "", b"", False
    while True:
        msg = json.loads(await asyncio.wait_for(ws.recv(), le.TIMEOUT_S))
        if "toolCall" in msg:
            def call(name, args):
                print("   ", Board.describe(name, args), flush=True)
                return board.call(name, args)
            responses, blocking = le.tool_responses(msg["toolCall"].get("functionCalls", []), call)
            await ws.send(json.dumps({"toolResponse": {"functionResponses": responses}}))
            tool_pending = blocking or not audio
            continue
        sc = msg.get("serverContent", {})
        said += sc.get("outputTranscription", {}).get("text", "")
        for part in sc.get("modelTurn", {}).get("parts", []):
            data = part.get("inlineData", {}).get("data")
            if data:
                audio += base64.b64decode(data)
                tool_pending = False
        if sc.get("turnComplete"):
            if tool_pending:
                tool_pending = False
                continue
            return said.strip(), audio


async def main_async(a) -> None:
    key = le.ev.load_key("gemini")
    prompt = (HERE / "system_prompt.md").read_text(encoding="utf-8")
    board = Board()
    loop = asyncio.get_running_loop()
    ws = None
    print(f"Alexa ({a.model}). Пиши запитання. /motion — датчик руху, /new — нова Сесія, /exit — кінець.\n")
    try:
        while True:
            try:
                line = await loop.run_in_executor(None, input, "Ти: ")
            except EOFError:
                break
            line = line.strip()
            if not line:
                continue
            if line in ("/exit", "/quit", "/q"):
                break
            if line == "/new":
                if ws:
                    await ws.close()
                ws = None
                print("    [нова Сесія: Alexa все забула]\n")
                continue
            if line == "/motion":
                # Окрема коротка Сесія лише для Жарту на рух, як на пристрої.
                print("    [датчик руху: окрема Сесія]")
                try:
                    started = time.monotonic()
                    motion_ws = await le.open_session(key, setup_message(a.model, prompt))
                    try:
                        said, audio = await ask(motion_ws, board, MOTION_EVENT)
                    finally:
                        await motion_ws.close()
                except (websockets.ConnectionClosed, asyncio.TimeoutError, RuntimeError) as e:
                    print(f"    [помилка з'єднання: {e}]\n")
                    continue
                print(f"Alexa: {said or '(мовчить)'}   ({time.monotonic() - started:.1f} с)\n", flush=True)
                if audio and not a.mute:
                    await loop.run_in_executor(None, play, audio)
                continue
            if line.startswith("/"):
                print("    [команди: /motion, /new, /exit]\n")
                continue
            text = line
            for attempt in (1, 2):
                try:
                    if ws is None:
                        ws = await le.open_session(key, setup_message(a.model, prompt))
                    started = time.monotonic()
                    said, audio = await ask(ws, board, text)
                    break
                except (websockets.ConnectionClosed, asyncio.TimeoutError) as e:
                    # Сервер закриває з'єднання після тиші: відкриваємо нову Сесію й пробуємо ще раз.
                    ws = None
                    if attempt == 2:
                        print(f"    [помилка з'єднання: {e}]\n")
                        said, audio = None, b""
            if said is None:
                continue
            print(f"Alexa: {said or '(мовчить)'}   ({time.monotonic() - started:.1f} с)\n", flush=True)
            if audio and not a.mute:
                await loop.run_in_executor(None, play, audio)
    finally:
        if ws:
            await ws.close()


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--model", default="gemini-3.8-live")
    ap.add_argument("--mute", action="store_true", help="не програвати звук")
    try:
        asyncio.run(main_async(ap.parse_args()))
    except KeyboardInterrupt:
        pass
    print("Бувай.")


if __name__ == "__main__":
    sys.exit(main())

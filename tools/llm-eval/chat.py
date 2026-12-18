#!/usr/bin/env python3
"""Жива розмова з Alexa на комп'ютері: ти пишеш, вона відповідає голосом.

Та сама модель, голос, системна інструкція й функції, що й у прошивці. Замість
мікрофона — текст із клавіатури, замість динаміка плати — динамік Mac (afplay).
Таймери імітуються тут же, тож «постав», «які є», «скасуй» працюють узгоджено.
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
import json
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


class Board:
    """Імітація плати: таймери, екран."""

    def __init__(self):
        self.timers = {}
        self.next_id = 1

    def call(self, name: str, args: dict):
        if name == "set_timer":
            if len(self.timers) >= 5:
                return {"ok": False, "error": "вже 5 таймерів"}
            tid = self.next_id
            self.next_id += 1
            self.timers[tid] = {"label": args.get("label", ""), "end": time.time() + float(args.get("seconds", 0)),
                                "announcement": args.get("announcement", "")}
            return {"ok": True, "id": tid}
        if name == "list_timers":
            now = time.time()
            return {"timers": [{"id": i, "label": t["label"], "seconds_left": max(0, round(t["end"] - now))}
                               for i, t in self.timers.items()]}
        if name == "cancel_timer":
            return {"ok": True} if self.timers.pop(args.get("id"), None) else {"ok": False, "error": "немає такого таймера"}
        if name == "get_time":
            return le.ev.local_time()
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
            responses, blocking = [], False
            for fc in msg["toolCall"].get("functionCalls", []):
                args = fc.get("args") or {}
                print("   ", Board.describe(fc["name"], args), flush=True)
                resp = {"result": board.call(fc["name"], args)}
                if fc["name"] in le.SILENT_FUNCTIONS:
                    resp["scheduling"] = "SILENT"
                else:
                    blocking = True
                responses.append({"id": fc.get("id"), "name": fc["name"], "response": resp})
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

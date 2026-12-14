#!/usr/bin/env python3
"""Записує справжні сесії Gemini Live у файли для тестів прошивки.

Проганяє записи з samples/ через live_eval.run_dialog і зберігає кожне
повідомлення сервера (та відповіді клієнта на виклики функцій) як рядок JSONL.
Звук у повідомленнях обрізається до кількох байтів, щоб файли були малими,
але лишалися справжнім base64.

    .venv/bin/python record_live.py               # усі записи → ../../firmware/components/live/test/fixtures
    .venv/bin/python record_live.py --out DIR 01-timer 05-cancel
"""

import argparse
import asyncio
import base64
import json
from pathlib import Path

import websockets

import live_eval as le

HERE = Path(__file__).resolve().parent
DEFAULT_OUT = HERE.parent.parent / "firmware" / "components" / "live" / "test" / "fixtures"
KEEP_AUDIO_BYTES = 48   # кратне 3, тож base64 лишається без доповнення


def shrink(msg: dict) -> dict:
    """Обрізає звук у serverContent.modelTurn.parts[].inlineData.data."""
    for part in msg.get("serverContent", {}).get("modelTurn", {}).get("parts", []):
        inline = part.get("inlineData")
        if inline and inline.get("data"):
            raw = base64.b64decode(inline["data"])
            inline["data"] = base64.b64encode(raw[:KEEP_AUDIO_BYTES]).decode()
            inline["originalBytes"] = len(raw)
    return msg


class Recorder:
    """Підміняє websockets.connect і пише обмін у файл."""

    def __init__(self, path: Path):
        self.path = path
        self.lines = []

    def log(self, direction: str, raw: str) -> None:
        msg = json.loads(raw)
        if direction == "client":
            if "realtimeInput" in msg:
                return   # тисячі шматків звуку з мікрофона тестам не потрібні
            if "setup" in msg:
                msg["setup"]["systemInstruction"] = {"parts": [{"text": "<system_prompt.md>"}]}
        else:
            msg = shrink(msg)
        self.lines.append(json.dumps({"dir": direction, "msg": msg}, ensure_ascii=False))

    def wrap(self, connect):
        rec = self

        async def connect_and_log(*args, **kwargs):
            ws = await connect(*args, **kwargs)
            send, recv = ws.send, ws.recv

            async def logged_send(raw):
                rec.log("client", raw)
                return await send(raw)

            async def logged_recv():
                raw = await recv()
                rec.log("server", raw)
                return raw

            ws.send, ws.recv = logged_send, logged_recv
            return ws

        return connect_and_log

    def save(self) -> None:
        self.path.write_text("\n".join(self.lines) + "\n", encoding="utf-8")


async def main_async(a) -> None:
    key = le.ev.load_key("gemini")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    prompt = (HERE / "system_prompt.md").read_text(encoding="utf-8")
    samples = sorted((HERE / "samples").glob("*.wav"))
    if a.names:
        samples = [s for s in samples if s.stem in a.names]
    original = websockets.connect
    for s in samples:
        rec = Recorder(out / f"{s.stem}.jsonl")
        le.websockets.connect = rec.wrap(original)
        try:
            r = await le.run_dialog(key, a.model, le.read_pcm(s), prompt, "Zephyr", "uk-UA")
        finally:
            le.websockets.connect = original
        rec.save()
        calls = ", ".join(n for n, _ in r["calls"]) or "—"
        print(f"{s.stem}: {len(rec.lines)} повідомлень, функції: {calls}, "
              f"сказала: «{r['said'][:60]}»", flush=True)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*", help="імена записів без .wav")
    ap.add_argument("--out", default=str(DEFAULT_OUT))
    ap.add_argument("--model", default="gemini-3.8-live")
    asyncio.run(main_async(ap.parse_args()))


if __name__ == "__main__":
    main()

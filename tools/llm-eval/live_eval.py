#!/usr/bin/env python3
"""Перевірка Gemini Live API на українських Зверненнях.

Два режими на тих самих записах (WAV, 16 кГц, моно, 16 біт):

  transcribe — лише розпізнавання мови (шлях A: замість Whisper);
  dialog     — повна голосова розмова: звук на вхід, звук на вихід (шлях B).

    .venv/bin/python live_eval.py                       # обидва режими, усі записи
    .venv/bin/python live_eval.py --mode dialog --voice Kore
    .venv/bin/python live_eval.py --samples ~/my-recordings

Звук іде в реальному темпі шматками по 100 мс, як надсилатиме плата.
Результати: results/live-<дата>/ — report.md і WAV-відповіді, щоб послухати.

Ключ: GEMINI_API_KEY у .env (як для eval.py). Потрібен пакет websockets
(встановлено в .venv цієї папки).
"""

import argparse
import asyncio
import base64
import json
import sys
import time
import wave
from datetime import datetime
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import websockets

import eval as ev  # той самий опис функцій, імітація плати та читання .env

HERE = Path(__file__).resolve().parent
URL = ("wss://generativelanguage.googleapis.com/ws/"
       "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent?key={key}")

IN_RATE = 16000
OUT_RATE = 24000          # Live віддає 16-біт PCM 24 кГц
CHUNK_MS = 100
TAIL_SILENCE_MS = 1200    # тиша після фрази, щоб серверний VAD зрозумів кінець
TIMEOUT_S = 45


def read_pcm(path: Path) -> bytes:
    with wave.open(str(path), "rb") as w:
        if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (IN_RATE, 1, 2):
            raise SystemExit(f"{path.name}: потрібен WAV 16 кГц, моно, 16 біт "
                             f"(afconvert -f WAVE -d LEI16@16000 -c 1 in out.wav)")
        return w.readframes(w.getnframes())


def write_wav(path: Path, pcm: bytes, rate: int) -> None:
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)


# Неблокувальні функції (лише екран): модель не чекає результату, а відповідь на них
# іде з scheduling SILENT, щоб модель не починала хід заново й не повторювала сказане.
SILENT_FUNCTIONS = {d["name"] for d in ev.LIVE_DECLARATIONS if d.get("behavior") == "NON_BLOCKING"}


def tool_responses(function_calls: List[dict], call) -> Tuple[List[dict], bool]:
    """Відповідь на один toolCall так, як відповідає плата (live_core.c, tool_call.respond).

    Усе одним повідомленням. Є блокувальний виклик — відповідь лише на блокувальні: відповідь
    на неблокувальний поруч із ним запускає ще один хід, і модель повторює всю Відповідь.
    Лише неблокувальні — відповідь на всі зі scheduling SILENT (без неї модель мовчить).
    call(name, args) виконує функцію й повертає результат. Повертає (відповіді, чи був блокувальний).
    """
    blocking = any(fc["name"] not in SILENT_FUNCTIONS for fc in function_calls)
    responses = []
    for fc in function_calls:
        result = call(fc["name"], fc.get("args") or {})
        silent = fc["name"] in SILENT_FUNCTIONS
        if silent and blocking:
            continue
        resp = {"result": result}
        if silent:
            resp["scheduling"] = "SILENT"
        responses.append({"id": fc.get("id"), "name": fc["name"], "response": resp})
    return responses, blocking


def gemini_tools() -> List[dict]:
    """Функції плати у форматі functionDeclarations, як їх шле прошивка."""
    return [{"functionDeclarations": ev.LIVE_DECLARATIONS}]


async def send_audio(ws, pcm: bytes, mark: dict) -> float:
    """Шле звук у реальному темпі. mark["end"] — момент, коли закінчилась сама фраза."""
    step = IN_RATE * 2 * CHUNK_MS // 1000
    for i in range(0, len(pcm), step):
        chunk = pcm[i:i + step]
        await ws.send(json.dumps({"realtimeInput": {"audio": {
            "data": base64.b64encode(chunk).decode(), "mimeType": f"audio/pcm;rate={IN_RATE}"}}}))
        await asyncio.sleep(CHUNK_MS / 1000)
    speech_end = mark["end"] = time.monotonic()
    silence = b"\0\0" * (IN_RATE * CHUNK_MS // 1000)
    for _ in range(TAIL_SILENCE_MS // CHUNK_MS):
        await ws.send(json.dumps({"realtimeInput": {"audio": {
            "data": base64.b64encode(silence).decode(), "mimeType": f"audio/pcm;rate={IN_RATE}"}}}))
        await asyncio.sleep(CHUNK_MS / 1000)
    await ws.send(json.dumps({"realtimeInput": {"audioStreamEnd": True}}))
    return speech_end


async def open_session(key: str, setup: dict):
    ws = await websockets.connect(URL.format(key=key), max_size=None, open_timeout=20)
    await ws.send(json.dumps({"setup": setup}))
    first = json.loads(await asyncio.wait_for(ws.recv(), TIMEOUT_S))
    if "setupComplete" not in first:
        await ws.close()
        raise RuntimeError(f"замість setupComplete прийшло: {json.dumps(first)[:300]}")
    return ws


# ---------------------------------------------------------------- transcribe

async def run_transcribe(key: str, model: str, pcm: bytes) -> Dict:
    setup = {
        "model": f"models/{model}",
        "generationConfig": {"responseModalities": ["TEXT"]},
        "inputAudioTranscription": {"languageCodes": ["uk-UA"]},
    }
    ws = await open_session(key, setup)
    out = {"text": "", "interim": 0, "latency": None, "error": None}
    try:
        mark: dict = {}
        sender = asyncio.create_task(send_audio(ws, pcm, mark))
        deadline = time.monotonic() + TIMEOUT_S
        while time.monotonic() < deadline:
            try:
                raw = await asyncio.wait_for(ws.recv(), 3 if sender.done() else TIMEOUT_S)
            except asyncio.TimeoutError:
                break  # після кінця звуку 3 с тиші від сервера — вважаємо, що все
            msg = json.loads(raw)
            sc = msg.get("serverContent", {})
            if "interimInputTranscription" in sc:
                out["interim"] += 1
            if sc.get("inputTranscription", {}).get("text"):
                # У режимі SMART текст накопичувальний, у VERBATIM — шматками.
                t = sc["inputTranscription"]["text"]
                out["text"] = t if t.startswith(out["text"]) else out["text"] + t
                if "end" in mark:
                    out["latency"] = time.monotonic() - mark["end"]
            if sc.get("turnComplete"):
                break
        await sender
    except websockets.ConnectionClosed as e:
        out["error"] = f"з'єднання закрито: {e.code} {e.reason}"
    finally:
        await ws.close()
    out["text"] = out["text"].strip()
    return out


# ---------------------------------------------------------------- dialog

async def run_dialog(key: str, model: str, pcm: bytes, system_prompt: str,
                     voice: Optional[str], language: Optional[str]) -> Dict:
    speech = {}
    if voice:
        speech["voiceConfig"] = {"prebuiltVoiceConfig": {"voiceName": voice}}
    if language:
        speech["languageCode"] = language
    gen = {"responseModalities": ["AUDIO"]}
    if speech:
        gen["speechConfig"] = speech
    setup = {
        "model": f"models/{model}",
        "generationConfig": gen,
        "systemInstruction": {"parts": [{"text": system_prompt}]},
        "tools": gemini_tools(),
        "inputAudioTranscription": {},
        "outputAudioTranscription": {},
    }
    ws = await open_session(key, setup)
    out = {"heard": "", "said": "", "audio": b"", "calls": [], "first_audio": None,
           "total": None, "error": None}
    tool_pending = False
    try:
        mark: dict = {}
        sender = asyncio.create_task(send_audio(ws, pcm, mark))
        deadline = time.monotonic() + TIMEOUT_S
        while time.monotonic() < deadline:
            try:
                raw = await asyncio.wait_for(ws.recv(), TIMEOUT_S)
            except asyncio.TimeoutError:
                out["error"] = "немає відповіді"
                break
            msg = json.loads(raw)
            if "toolCall" in msg:
                def call(name, args):
                    out["calls"].append((name, args))
                    return ev.fake_tool(name, args)
                responses, blocking = tool_responses(msg["toolCall"].get("functionCalls", []), call)
                await ws.send(json.dumps({"toolResponse": {"functionResponses": responses}}))
                # хід із викликом закінчиться, а мова прийде в наступному
                tool_pending = blocking or not out["audio"]
                continue
            sc = msg.get("serverContent", {})
            if sc.get("inputTranscription", {}).get("text"):
                out["heard"] += sc["inputTranscription"]["text"]
            if sc.get("outputTranscription", {}).get("text"):
                out["said"] += sc["outputTranscription"]["text"]
            for part in sc.get("modelTurn", {}).get("parts", []):
                data = part.get("inlineData", {}).get("data")
                if data:
                    if out["first_audio"] is None and "end" in mark:
                        out["first_audio"] = time.monotonic() - mark["end"]
                    out["audio"] += base64.b64decode(data)
                    tool_pending = False
            if sc.get("turnComplete"):
                if tool_pending:
                    tool_pending = False
                    continue
                if "end" in mark:
                    out["total"] = time.monotonic() - mark["end"]
                break
        if not sender.done():
            sender.cancel()
        elif sender.exception() and not out["error"]:
            out["error"] = str(sender.exception())
    except websockets.ConnectionClosed as e:
        out["error"] = f"з'єднання закрито: {e.code} {e.reason}"
    finally:
        await ws.close()
    out["heard"], out["said"] = out["heard"].strip(), out["said"].strip()
    return out


# ---------------------------------------------------------------- main

def fmt_s(x: Optional[float]) -> str:
    return f"{x:.2f}" if x is not None else "—"


async def main_async(a) -> int:
    key = ev.load_key("gemini")
    samples = sorted(Path(a.samples).glob("*.wav"))
    if not samples:
        raise SystemExit(f"У {a.samples} немає WAV-файлів.")
    out_dir = HERE / "results" / ("live-" + datetime.now().strftime("%Y-%m-%d_%H%M%S"))
    out_dir.mkdir(parents=True)
    system_prompt = (HERE / "system_prompt.md").read_text(encoding="utf-8")
    L = [f"# Gemini Live, {datetime.now():%Y-%m-%d %H:%M}\n",
         "Затримка рахується від кінця самої фрази. Вона включає паузу, яку сервер чекає, "
         "щоб вирішити, що людина договорила (скрипт дописує 1,2 с тиші).\n"]

    if a.mode in ("transcribe", "both"):
        L += [f"## Розпізнавання: `{a.transcribe_model}`\n",
              "| Запис | Розпізнано | Затримка після фрази, с |", "| --- | --- | --- |"]
        for s in samples:
            try:
                r = await run_transcribe(key, a.transcribe_model, read_pcm(s))
            except Exception as e:  # noqa: BLE001
                r = {"text": "", "latency": None, "error": str(e)}
            text = r["text"] or f"помилка: {r.get('error')}"
            print(f"[transcribe] {s.stem}: {text}  ({fmt_s(r['latency'])} с)", flush=True)
            L.append(f"| {s.stem} | {ev.md_cell(text)} | {fmt_s(r['latency'])} |")
        L.append("")

    if a.mode in ("dialog", "both"):
        L += [f"## Розмова: `{a.dialog_model}`, голос {a.voice or 'за замовчуванням'}, "
              f"мова {a.language or 'не задана'}\n",
              "| Запис | Почула | Сказала | Функції | Перший звук, с | Уся відповідь, с | Файл |",
              "| --- | --- | --- | --- | --- | --- | --- |"]
        for s in samples:
            try:
                r = await run_dialog(key, a.dialog_model, read_pcm(s), system_prompt,
                                     a.voice, a.language)
            except Exception as e:  # noqa: BLE001
                r = {"heard": "", "said": "", "audio": b"", "calls": [], "first_audio": None,
                     "total": None, "error": str(e)}
            fname = ""
            if r["audio"]:
                fname = f"{s.stem}.wav"
                write_wav(out_dir / fname, r["audio"], OUT_RATE)
            said = r["said"] or (f"помилка: {r['error']}" if r["error"] else "")
            print(f"[dialog] {s.stem}: почула «{r['heard']}» → «{said}» "
                  f"({fmt_s(r['first_audio'])} с до звуку)", flush=True)
            L.append(f"| {s.stem} | {ev.md_cell(r['heard'])} | {ev.md_cell(said)} "
                     f"| {ev.fmt_calls(r['calls'])} | {fmt_s(r['first_audio'])} "
                     f"| {fmt_s(r['total'])} | {fname} |")
        L.append("")

    (out_dir / "report.md").write_text("\n".join(L), encoding="utf-8")
    print(f"\nЗвіт і аудіо: {out_dir}")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mode", choices=["transcribe", "dialog", "both"], default="both")
    ap.add_argument("--samples", default=str(HERE / "samples"), help="папка з WAV 16 кГц моно")
    ap.add_argument("--transcribe-model", default="gemini-transcribe-live-1")
    ap.add_argument("--dialog-model", default="gemini-3.8-live")
    ap.add_argument("--voice", default=None, help="напр. Kore, Aoede, Leda (жіночі)")
    ap.add_argument("--language", default="uk-UA", help="мова голосу; '' — не задавати")
    a = ap.parse_args()
    a.language = a.language or None
    return asyncio.run(main_async(a))


if __name__ == "__main__":
    sys.exit(main())

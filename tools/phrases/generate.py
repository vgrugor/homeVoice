#!/usr/bin/env python3
"""Озвучує Заготовлені фрази голосом Alexa (Gemini TTS, голос Zephyr).

    python3 tools/phrases/generate.py            # усі фрази з phrases.json
    python3 tools/phrases/generate.py listen_1   # лише вказані id

Вихід:
  firmware/assets/phrases/<id>.pcm  — сирий PCM 24 кГц, моно, 16 біт (комітиться);
  tools/phrases/preview/<id>.wav    — те саме у WAV, щоб послухати (не комітиться).

Тиша на початку й у кінці обрізається. Ключ: GEMINI_API_KEY з оточення або
з tools/llm-eval/.env. Лише стандартна бібліотека Python 3.9+.
"""

import array
import base64
import io
import json
import os
import sys
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
OUT_DIR = ROOT / "firmware" / "assets" / "phrases"
PREVIEW_DIR = HERE / "preview"

MODEL = "gemini-3.8-flash-tts"
VOICE = "Zephyr"  # той самий голос, що й у Gemini Live (ADR-0002)
RATE = 24000
API = "https://generativelanguage.googleapis.com/v1beta/models/{model}:generateContent?key={key}"

SILENCE_LEVEL = 600   # амплітуда, нижче якої вважаємо тишею (з 32767)
PAD_MS = 30           # скільки тиші лишити з кожного боку
MIN_GAP_S = 21        # безкоштовний рівень gemini-3.8-flash-tts: 3 запити за хвилину


def load_key() -> str:
    key = os.environ.get("GEMINI_API_KEY")
    env = ROOT / "tools" / "llm-eval" / ".env"
    if not key and env.exists():
        for line in env.read_text(encoding="utf-8").splitlines():
            if line.strip().startswith("GEMINI_API_KEY="):
                key = line.split("=", 1)[1].strip().strip("'\"")
    if not key:
        raise SystemExit("Задайте GEMINI_API_KEY (оточення або tools/llm-eval/.env).")
    return key


def synthesize(key: str, text: str) -> bytes:
    """Повертає PCM 24 кГц моно 16 біт."""
    body = {
        "contents": [{"parts": [{"text": text}]}],
        "generationConfig": {
            "responseModalities": ["AUDIO"],
            "speechConfig": {"voiceConfig": {"prebuiltVoiceConfig": {"voiceName": VOICE}}},
        },
    }
    req = urllib.request.Request(API.format(model=MODEL, key=key), data=json.dumps(body).encode(),
                                 headers={"Content-Type": "application/json"}, method="POST")
    for attempt in range(4):
        try:
            with urllib.request.urlopen(req, timeout=90) as r:
                resp = json.loads(r.read())
            break
        except urllib.error.HTTPError as e:
            if e.code in (429, 500, 503) and attempt < 3:
                time.sleep(MIN_GAP_S * (attempt + 1))
                continue
            raise SystemExit(f"Gemini TTS: HTTP {e.code}: {e.read().decode()[:300]}")
    part = resp["candidates"][0]["content"]["parts"][0]["inlineData"]
    data = base64.b64decode(part["data"])
    mime = part.get("mimeType", "").lower()
    if mime.startswith("audio/wav") or data[:4] == b"RIFF":
        with wave.open(io.BytesIO(data)) as w:
            if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (RATE, 1, 2):
                raise SystemExit(f"Неочікуваний формат від TTS: {w.getparams()}")
            return w.readframes(w.getnframes())
    if "rate=24000" not in mime.replace(" ", ""):
        raise SystemExit(f"Неочікуваний формат від TTS: {mime}")
    return data


def trim(pcm: bytes) -> bytes:
    s = array.array("h", pcm)
    if sys.byteorder != "little":
        s.byteswap()
    loud = [i for i, v in enumerate(s) if abs(v) > SILENCE_LEVEL]
    if not loud:
        return pcm
    pad = RATE * PAD_MS // 1000
    a, b = max(0, loud[0] - pad), min(len(s), loud[-1] + pad)
    out = s[a:b]
    if sys.byteorder != "little":
        out.byteswap()
    return out.tobytes()


def main() -> int:
    phrases = json.loads((HERE / "phrases.json").read_text(encoding="utf-8"))
    wanted = set(sys.argv[1:])
    if wanted:
        phrases = [p for p in phrases if p["id"] in wanted]
    key = load_key()
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    PREVIEW_DIR.mkdir(exist_ok=True)
    for n, p in enumerate(phrases):
        if n:
            time.sleep(MIN_GAP_S)
        pcm = trim(synthesize(key, p["text"]))
        (OUT_DIR / f"{p['id']}.pcm").write_bytes(pcm)
        with wave.open(str(PREVIEW_DIR / f"{p['id']}.wav"), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(pcm)
        print(f"{p['id']:15} {len(pcm) / (RATE * 2):4.2f} с  «{p['text']}»", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())

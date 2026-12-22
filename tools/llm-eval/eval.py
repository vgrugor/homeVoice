#!/usr/bin/env python3
"""Порівняння мовних моделей Groq на типових Зверненнях HomeVoice.

Проганяє кожен випадок із cases.json через кожну модель, імітує функції
плати (таймери, екран), перевіряє виклики функцій і пише звіт у results/.

    export GROQ_API_KEY=...
    python3 eval.py                      # усі моделі за замовчуванням
    python3 eval.py --models qwen/qwen3-32b --repeat 3
    python3 eval.py --only timer-basic,timer-cancel
    python3 eval.py --list-models        # що зараз доступно на Groq
    python3 eval.py --list-models gemini # те саме для Google Gemini
    python3 eval.py --models openai/gpt-oss-120b,gemini:gemini-3.8-flash

Модель без префікса йде в Groq; з префіксом «gemini:» — у Google Gemini.
    python3 eval.py --dry-run            # без мережі: показати запит

Лише стандартна бібліотека Python 3.9+.
"""

import argparse
import json
import os
import re
import statistics
import sys
import time
import urllib.error
import urllib.request
from datetime import datetime
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

HERE = Path(__file__).resolve().parent
# Обидва постачальники мають сумісний з OpenAI API: різні лише адреса й ключ.
PROVIDERS = {
    "groq": {
        "base": "https://api.groq.com/openai/v1",
        "env": "GROQ_API_KEY",
        "key_prefix": "gsk_",
        "where": "console.groq.com/keys",
    },
    "gemini": {
        "base": "https://generativelanguage.googleapis.com/v1beta/openai",
        "env": "GEMINI_API_KEY",
        "key_prefix": "",
        "where": "aistudio.google.com/apikey",
    },
}
USER_AGENT = "homevoice-llm-eval/1.0"

DEFAULT_MODELS = ["openai/gpt-oss-120b", "openai/gpt-oss-20b", "qwen/qwen3.8-27b"]

# Голосовому помічнику важлива затримка, тому міркування вимкнені або мінімальні.
# Якщо Groq відхилить параметр, підправте його тут.
MODEL_PARAMS = {
    "openai/gpt-oss": {"reasoning_effort": "low"},
    "qwen/qwen3": {"reasoning_effort": "none"},
    # У Gemini 3+ міркування не вимикаються. Найменший рівень залежить від моделі:
    # gemini-3.8-flash не приймає «minimal». Порядок важливий: перший збіг префікса.
    "gemini-3.8-flash": {"reasoning_effort": "low"},
    "gemini-": {"reasoning_effort": "minimal"},
}

MAX_TOOL_ROUNDS = 4

# Довше не чекаємо: це вже денний ліміт, і модель вибуває з прогону.
MAX_RATE_LIMIT_WAIT = 120


class RateLimited(RuntimeError):
    pass

# Опис функцій плати живе в прошивці, щоб прошивка й тести не розійшлися.
FUNCTION_DECLARATIONS = HERE.parent.parent / "firmware" / "components" / "live" / "function_declarations.json"
# Опис функцій у форматі Gemini Live: поле behavior (BLOCKING / NON_BLOCKING) лише для Live.
LIVE_DECLARATIONS = json.loads(FUNCTION_DECLARATIONS.read_text(encoding="utf-8"))
TOOLS = [
    {"type": "function",
     "function": {**{k: v for k, v in d.items() if k != "behavior"},
                  "parameters": d.get("parameters", {"type": "object", "properties": {}})}}
    for d in LIVE_DECLARATIONS
]
EMOTIONS = next(d for d in json.loads(FUNCTION_DECLARATIONS.read_text(encoding="utf-8"))
                if d["name"] == "show_emotion")["parameters"]["properties"]["name"]["enum"]

# Що «плата» має на момент кожного випадку.
FAKE_TIMERS = [
    {"id": 1, "label": "пельмені", "remaining_seconds": 420},
    {"id": 2, "label": "чай", "remaining_seconds": 95},
]
FAKE_ALARMS = [
    {"id": 4, "label": "підйом", "at": "07:30", "day": "завтра"},
]
# Прогноз «плати» — як weather_result у firmware/components/weather: сніг сьогодні, дощ завтра.
FAKE_WEATHER = [
    {"day": "сьогодні", "date": "2026-12-19", "now": {"temp": -2, "feels": -7, "sky": "слабкий сніг", "wind": 4},
     "min": -4, "max": 1, "sky": "сніг", "precip_prob": 70, "precip_mm": 3.3, "wind_max": 7},
    {"day": "завтра", "date": "2026-12-20", "min": 1, "max": 5, "sky": "дощ",
     "precip_prob": 85, "precip_mm": 6.1, "wind_max": 6},
    {"day": "післязавтра", "date": "2026-12-21", "min": -8, "max": 0, "sky": "ясно",
     "precip_prob": 0, "precip_mm": 0, "wind_max": 3},
]

# Світильник надворі — як lights_result у firmware/components/lights: усе вимкнено, −3,4 °C.
FAKE_LIGHTS = {"levels": {"all": 0, "front": 0, "middle": 0, "back": 0},
               "timer_remaining_min": None, "temperature_c": -3.4}
# Мережа — як power_function у firmware/main/app.c. Випадок може задати свою полем «power».
FAKE_POWER = {"mains": False, "since_day": "сьогодні", "since": "14:05", "duration": "35 хв"}
LIGHT_ZONES = ("all", "front", "middle", "back")

# Чоловічі форми, яких Alexa не має вживати про себе. Евристика, не вирок.
MASCULINE_SELF = re.compile(
    r"\b(поставив|зробив|почув|скасував|зрозумів|встановив|знайшов|"
    r"запам'ятав|запам’ятав|перевірив|додав|вимкнув|увімкнув|показав|вивів)\b"
    r"|\bя\s+(готовий|радий)\b",
    re.IGNORECASE,
)
# Те, що синтезатор зачитав би вголос, але не має: виклики функцій і ремарки.
SPOKEN_TOOL = re.compile(r"\b(show_text|show_emotion|set_timer|set_alarm|list_timers|cancel_timer|get_time|get_power|get_weather|get_lights|set_light|set_light_timer)\b|\w+\(\{")
STAGE_DIRECTION = re.compile(r"\([^)]*\)")
MARKDOWN = re.compile(r"(\*\*|__|^#|^\s*[-*] |`)", re.MULTILINE)
EMOJI = re.compile("[\U0001F300-\U0001FAFF\u2600-\u27BF]")


# ---------------------------------------------------------------- HTTP

def split_spec(spec: str) -> Tuple[str, str]:
    """«gemini:gemini-3.8-flash» → ("gemini", "gemini-3.8-flash"); без префікса — Groq."""
    provider, sep, model = spec.partition(":")
    if sep and provider in PROVIDERS:
        return provider, model
    return "groq", spec


def load_key(provider: str) -> str:
    info = PROVIDERS[provider]
    key = os.environ.get(info["env"]) or read_dotenv(HERE / ".env").get(info["env"])
    if not key:
        raise SystemExit(f"Задайте {info['env']} у .env (ключ: {info['where']}).")
    if not key.isascii() or not key.startswith(info["key_prefix"]):
        raise SystemExit(f"{info['env']} не схожий на справжній ключ: можливо, там досі заглушка.")
    return key


def retry_wait(e: urllib.error.HTTPError, text: str, attempt: int) -> float:
    if e.headers.get("retry-after"):
        return float(e.headers["retry-after"])
    m = re.search(r'"retryDelay":\s*"(\d+(?:\.\d+)?)s"', text)  # так відповідає Gemini
    return float(m.group(1)) if m else float(2 ** attempt)


def api_request(method: str, path: str, key: str, body: Optional[dict] = None,
                provider: str = "groq") -> dict:
    data = json.dumps(body).encode() if body is not None else None
    for attempt in range(6):
        req = urllib.request.Request(
            PROVIDERS[provider]["base"] + path,
            data=data,
            method=method,
            headers={
                "Authorization": "Bearer " + key,
                "Content-Type": "application/json",
                "User-Agent": USER_AGENT,
            },
        )
        try:
            t0 = time.monotonic()
            with urllib.request.urlopen(req, timeout=60) as resp:
                out = json.loads(resp.read())
            out["_elapsed"] = time.monotonic() - t0  # без пауз після 429
            return out
        except urllib.error.HTTPError as e:
            text = e.read().decode(errors="replace")
            if e.code in (500, 502, 503) and attempt < 3:  # тимчасове перевантаження
                print(f"    {e.code}, повтор через {5 * (attempt + 1)} с…", flush=True)
                time.sleep(5 * (attempt + 1))
                continue
            if e.code == 429 and attempt < 5:
                wait = retry_wait(e, text, attempt)
                if wait > MAX_RATE_LIMIT_WAIT:
                    raise RateLimited(f"ліміт {provider}: просить чекати {wait:.0f} с. {text[:300]}") from None
                print(f"    429, чекаю {wait:.0f} с…", flush=True)
                time.sleep(wait)
                continue
            raise RuntimeError(f"HTTP {e.code}: {text[:500]}") from None
    raise RuntimeError("забагато 429 поспіль")


def model_params(model: str) -> dict:
    for prefix, params in MODEL_PARAMS.items():
        if model.startswith(prefix):
            return dict(params)
    return {}


# ---------------------------------------------------------------- run one case

WEEKDAYS = ["понеділок", "вівторок", "середа", "четвер", "п'ятниця", "субота", "неділя"]


def local_time() -> dict:
    """Те саме, що повертає get_time на платі: місцевий час комп'ютера."""
    now = time.localtime()
    return {"time": time.strftime("%H:%M", now), "date": time.strftime("%Y-%m-%d", now),
            "weekday": WEEKDAYS[now.tm_wday]}


def fake_tool(name: str, args: dict, power: Optional[dict] = None) -> Any:
    if name == "get_power":
        return power or FAKE_POWER
    if name == "get_time":
        return local_time()
    if name == "list_timers":
        return {"timers": FAKE_TIMERS, "alarms": FAKE_ALARMS}
    if name == "set_timer":
        return {"id": 3}
    if name == "set_alarm":
        m = re.fullmatch(r"(\d{1,2}):(\d{2})", str(args.get("time", "")).strip())
        if not m or int(m[1]) > 23 or int(m[2]) > 59:
            return {"error": "час у форматі ГГ:ХХ"}
        return {"id": 5, "at": f"{int(m[1]):02d}:{m[2]}", "day": "завтра"}
    if name == "get_weather":
        day = args.get("day")
        if not isinstance(day, int) or isinstance(day, bool) or not 0 <= day <= 2:
            return {"error": "день від 0 до 2"}
        return FAKE_WEATHER[day]
    if name in ("get_lights", "set_light", "set_light_timer"):
        return fake_lights(name, args)
    if name == "cancel_timer":
        ok = any(t["id"] == args.get("id") for t in FAKE_TIMERS + FAKE_ALARMS)
        return {"result": "ok"} if ok else {"error": "немає таймера чи будильника з таким id"}
    return {"ok": True}


def whole_arg(args: dict, key: str, top: int) -> Optional[int]:
    v = args.get(key)
    if isinstance(v, bool) or not isinstance(v, (int, float)) or v != int(v) or not 0 <= v <= top:
        return None
    return int(v)


def fake_lights(name: str, args: dict, state: Optional[dict] = None) -> dict:
    """Те саме, що повертає плата через lights_fetch_call. state змінюється (chat.py тримає свій)."""
    state = state if state is not None else json.loads(json.dumps(FAKE_LIGHTS))
    if args.get("place") != "outdoor":
        return {"error": "place — лише outdoor"}
    if name == "set_light":
        zone, level = args.get("zone"), whole_arg(args, "level", 100)
        if zone not in LIGHT_ZONES:
            return {"error": "zone — all, front, middle чи back"}
        if level is None:
            return {"error": "level — ціле від 0 до 100"}
        levels = state["levels"]
        for z in (("front", "middle", "back") if zone == "all" else (zone,)):
            levels[z] = level
        same = levels["front"] == levels["middle"] == levels["back"]
        levels["all"] = levels["front"] if same else None
    elif name == "set_light_timer":
        minutes = whole_arg(args, "minutes", 240)
        if minutes is None:
            return {"error": "minutes — ціле від 0 до 240"}
        state["timer_remaining_min"] = minutes or None
    return json.loads(json.dumps(state))


def strip_think(text: str) -> str:
    return re.sub(r"<think>.*?</think>", "", text or "", flags=re.DOTALL).strip()


def build_messages(system_prompt: str, case: dict) -> List[dict]:
    return (
        [{"role": "system", "content": system_prompt}]
        + list(case.get("history", []))
        + [{"role": "user", "content": case["utterance"]}]
    )


def run_case(spec: str, key: str, system_prompt: str, case: dict, label: Optional[str] = None) -> dict:
    provider, model = split_spec(spec)
    messages = build_messages(system_prompt, case)
    calls: List[Tuple[str, dict]] = []
    tokens = 0
    api_time = 0.0
    first_latency = None
    reply = ""
    error = None

    try:
        for _ in range(MAX_TOOL_ROUNDS):
            body = {
                "model": model,
                "messages": messages,
                "tools": TOOLS,
                "tool_choice": "auto",
                "temperature": 0.6,
                "max_completion_tokens": 1024,
            }
            body.update(model_params(model))
            resp = api_request("POST", "/chat/completions", key, body, provider)
            if first_latency is None:
                first_latency = resp["_elapsed"]
            api_time += resp["_elapsed"]
            tokens += (resp.get("usage") or {}).get("total_tokens", 0)
            msg = resp["choices"][0]["message"]
            tool_calls = msg.get("tool_calls") or []

            if not tool_calls:
                reply = strip_think(msg.get("content") or "")
                break

            messages.append({
                "role": "assistant",
                "content": msg.get("content") or "",
                "tool_calls": tool_calls,
            })
            for tc in tool_calls:
                name = tc["function"]["name"]
                try:
                    args = json.loads(tc["function"].get("arguments") or "{}")
                except json.JSONDecodeError:
                    args = {"_unparsed": tc["function"].get("arguments")}
                calls.append((name, args))
                messages.append({
                    "role": "tool",
                    "tool_call_id": tc["id"],
                    "content": json.dumps(fake_tool(name, args, case.get("power")), ensure_ascii=False),
                })
        else:
            error = f"понад {MAX_TOOL_ROUNDS} раунди викликів функцій"
    except RateLimited:
        raise
    except Exception as e:  # noqa: BLE001 — у звіт, а не падіння всього прогону
        error = str(e)

    result = {
        "model": label or spec,
        "case": case["id"],
        "calls": calls,
        "reply": reply,
        "tokens": tokens,
        "latency_total": api_time,
        "latency_first": first_latency,
        "error": error,
    }
    result["failures"], result["flags"] = check(case, result)
    return result


# ---------------------------------------------------------------- checks

def sentences(text: str) -> int:
    parts = [p for p in re.split(r"[.!?…]+(?:\s|$)", text.strip()) if p.strip()]
    return len(parts)


def call_matches(spec: dict, name: str, args: dict) -> bool:
    if spec["name"] != name:
        return False
    for k, v in spec.get("args_equal", {}).items():
        if args.get(k) != v:
            return False
    for k in spec.get("args_present", []):
        if not str(args.get(k) or "").strip():
            return False
    for k, v in spec.get("args_contains", {}).items():
        if v.lower() not in str(args.get(k) or "").lower():
            return False
    # «7:30» і «07:30» — той самий час: плата приймає обидва
    for k, v in spec.get("args_time", {}).items():
        m = re.fullmatch(r"(\d{1,2}):(\d{2})", str(args.get(k) or "").strip())
        if not m or f"{int(m[1]):02d}:{m[2]}" != v:
            return False
    return True


def check(case: dict, r: dict) -> Tuple[List[str], List[str]]:
    exp = case.get("expect", {})
    fails: List[str] = []
    flags: List[str] = []
    if r["error"]:
        return [f"помилка: {r['error']}"], flags

    for spec in exp.get("calls", []):
        if not any(call_matches(spec, n, a) for n, a in r["calls"]):
            fails.append("немає виклику " + json.dumps(spec, ensure_ascii=False))
    for name in exp.get("forbid", []):
        if any(n == name for n, _ in r["calls"]):
            fails.append(f"зайвий виклик {name}")
    for spec in exp.get("forbid_args", []):
        if any(call_matches(spec, n, a) for n, a in r["calls"]):
            fails.append("заборонений виклик " + json.dumps(spec, ensure_ascii=False))
    for s in exp.get("reply_contains", []):
        if s.lower() not in r["reply"].lower():
            fails.append(f"у відповіді немає «{s}»")
    for s in exp.get("reply_not_contains", []):
        if s.lower() in r["reply"].lower():
            fails.append(f"у відповіді є «{s}»")
    any_of = exp.get("reply_contains_any")
    if any_of and not any(s.lower() in r["reply"].lower() for s in any_of):
        fails.append("у відповіді немає жодного з " + ", ".join(any_of))

    if not r["reply"]:
        fails.append("порожня відповідь")
    n = sentences(r["reply"])
    if n > exp.get("max_sentences", 3):
        fails.append(f"задовга відповідь: {n} речень")

    if MASCULINE_SELF.search(r["reply"]):
        fails.append("чоловічий рід про себе")
    if SPOKEN_TOOL.search(r["reply"]):
        fails.append("виклик функції в тексті")
    if STAGE_DIRECTION.search(r["reply"]):
        fails.append("ремарка в дужках")

    # Прапорці для людини: не провал, але варто подивитися.
    if any(MASCULINE_SELF.search(str(a.get("announcement", ""))) for _, a in r["calls"]):
        flags.append("чоловічий рід в оголошенні?")
    if MARKDOWN.search(r["reply"]):
        flags.append("markdown")
    if EMOJI.search(r["reply"]):
        flags.append("емодзі")
    for name, args in r["calls"]:
        if name == "show_text" and len(str(args.get("text", ""))) > 40:
            flags.append("довгий show_text")
    return fails, flags


# ---------------------------------------------------------------- report

def fmt_calls(calls: List[Tuple[str, dict]]) -> str:
    if not calls:
        return "—"
    return "<br>".join(f"`{n}({json.dumps(a, ensure_ascii=False)})`" for n, a in calls)


def md_cell(text: str) -> str:
    return (text or "").replace("|", "\\|").replace("\n", " ")


def write_report(results: List[dict], models: List[str], cases: List[dict], repeat: int,
                 limited: Optional[Dict[str, str]] = None) -> Path:
    out_dir = HERE / "results"
    out_dir.mkdir(exist_ok=True)
    path = out_dir / (datetime.now().strftime("%Y-%m-%d_%H%M%S") + ".md")
    L: List[str] = []
    L.append(f"# Порівняння моделей, {datetime.now():%Y-%m-%d %H:%M}\n")
    L.append(f"Випадків: {len(cases)}, повторів: {repeat}.\n")
    L.append("| Модель | Пройдено | Перший запит, медіана, с | Усе звернення, медіана, с | Токенів на звернення | Прапорців |")
    L.append("| --- | --- | --- | --- | --- | --- |")
    for m in models:
        rs = [r for r in results if r["model"] == m]
        ok = sum(1 for r in rs if not r["failures"])
        first = [r["latency_first"] for r in rs if r["latency_first"]]
        total = [r["latency_total"] for r in rs if not r["error"]]
        med_first = f"{statistics.median(first):.2f}" if first else "—"
        med_total = f"{statistics.median(total):.2f}" if total else "—"
        avg_tokens = round(statistics.mean(r["tokens"] for r in rs)) if rs else 0
        flags = sum(len(r["flags"]) for r in rs)
        L.append(f"| `{m}` | {ok}/{len(rs)} | {med_first} | {med_total} | {avg_tokens} | {flags} |")

    for m, why in (limited or {}).items():
        L.append(f"\n⛔ `{m}` вибула через ліміт: {md_cell(why)}")
    L.append("\nЯкість української та жартів автоматично не перевіряється: прочитайте відповіді нижче.\n")
    for case in cases:
        L.append(f"## {case['id']}\n")
        L.append(f"> {case['utterance']}\n")
        if case.get("note"):
            L.append(f"_{case['note']}_\n")
        L.append("| Модель | Результат | Виклики | Відповідь |")
        L.append("| --- | --- | --- | --- |")
        for r in (r for r in results if r["case"] == case["id"]):
            status = "✅" if not r["failures"] else "❌ " + "; ".join(r["failures"])
            if r["flags"]:
                status += " ⚠️ " + ", ".join(r["flags"])
            L.append(
                f"| `{r['model']}` | {md_cell(status)} | {fmt_calls(r['calls'])} | {md_cell(r['reply'])} |"
            )
        L.append("")
    path.write_text("\n".join(L), encoding="utf-8")
    return path


# ---------------------------------------------------------------- main

def read_dotenv(path: Path) -> Dict[str, str]:
    """Мінімальний читач .env: рядки KEY=value, # — коментар."""
    if not path.exists():
        return {}
    out = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#") and "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip().strip("'\"")
    return {k: v for k, v in out.items() if v}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--models", default=",".join(DEFAULT_MODELS), help="через кому")
    ap.add_argument("--only", help="id випадків через кому")
    ap.add_argument("--prompts", default="uk",
                    help="варіанти системної інструкції через кому: uk — system_prompt.md, інша назва — system_prompt.<назва>.md")
    ap.add_argument("--repeat", type=int, default=1, help="скільки разів проганяти кожен випадок")
    ap.add_argument("--delay", type=float, default=2.0, help="пауза між запитами, с (безкоштовні ліміти)")
    ap.add_argument("--list-models", nargs="?", const="groq", choices=list(PROVIDERS),
                    help="показати моделі постачальника (groq за замовчуванням)")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    prompts: Dict[str, str] = {}
    for name in [x.strip() for x in a.prompts.split(",") if x.strip()]:
        f = HERE / ("system_prompt.md" if name == "uk" else f"system_prompt.{name}.md")
        if not f.exists():
            print(f"Немає файлу {f.name} для варіанта «{name}».", file=sys.stderr)
            return 2
        prompts[name] = f.read_text(encoding="utf-8")
    system_prompt = next(iter(prompts.values()))
    cases = json.loads((HERE / "cases.json").read_text(encoding="utf-8"))
    if a.only:
        wanted = set(a.only.split(","))
        cases = [c for c in cases if c["id"] in wanted]
        if not cases:
            print("Жодного випадку з такими id.", file=sys.stderr)
            return 2
    models = [m.strip() for m in a.models.split(",") if m.strip()]

    if a.dry_run:
        print(f"Моделі: {', '.join(models)}")
        print(f"Випадки ({len(cases)}): {', '.join(c['id'] for c in cases)}")
        prov, mid = split_spec(models[0])
        print(f"Постачальник: {prov}, {PROVIDERS[prov]['base']}")
        sample = {"model": mid, "messages": build_messages(system_prompt, cases[0]), "tools": TOOLS}
        sample.update(model_params(mid))
        print(json.dumps(sample, ensure_ascii=False, indent=2)[:3000])
        return 0

    if a.list_models:
        key = load_key(a.list_models)
        data = api_request("GET", "/models", key, provider=a.list_models)["data"]
        for m in sorted(x["id"] for x in data):
            print(m.removeprefix("models/"))
        return 0

    keys = {prov: load_key(prov) for prov in {split_spec(m)[0] for m in models}}

    # Варіант = модель × інструкція. Чергуємо моделі, щоб розподілити навантаження на ліміти.
    variants = [(m, p) for m in models for p in prompts]
    label = (lambda m, p: f"{m} · {p}") if len(prompts) > 1 else (lambda m, p: m)
    labels = [label(m, p) for m, p in variants]
    results = []
    total = len(variants) * len(cases) * a.repeat
    i = 0
    limited: Dict[str, str] = {}
    try:
        for _ in range(a.repeat):
            for case in cases:
                for model, pname in variants:
                    i += 1
                    if model in limited:
                        continue
                    lab = label(model, pname)
                    try:
                        r = run_case(model, keys[split_spec(model)[0]], prompts[pname], case, lab)
                    except RateLimited as e:
                        limited[model] = str(e)
                        print(f"[{i}/{total}] ⛔ {model}: {e}. Модель вибуває.", flush=True)
                        continue
                    mark = "✅" if not r["failures"] else "❌"
                    print(f"[{i}/{total}] {mark} {lab} · {case['id']}: {r['reply'][:70]}", flush=True)
                    for f in r["failures"]:
                        print(f"      {f}", flush=True)
                    results.append(r)
                    time.sleep(a.delay)
    except KeyboardInterrupt:
        print("\nПерервано: пишу звіт з того, що встигли.", flush=True)

    path = write_report(results, labels, cases, a.repeat, limited)
    print(f"\nЗвіт: {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

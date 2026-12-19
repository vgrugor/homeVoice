# HomeVoice

## Agent skills

### Issue tracker

Issues and specs are tracked as local markdown files under `.scratch/<feature>/`. See `docs/agents/issue-tracker.md`.

### Triage labels

Default vocabulary: `needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix` (recorded as a `Status:` line in each issue file). See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: one `GLOSSARY.md` and `docs/adr/` at the repo root. See `docs/agents/domain.md`.

### Board

Flash, build or read the serial log of the ESP32-S3 board: follow `docs/agents/flashing.md` (environment, port, `app-flash` vs `flash`, log script, gotchas).

### Voice check

Check a change on the board by talking to the assistant yourself through the Mac's speaker, instead of asking the person to speak: `tools/voice-check/talk.py`, steps in `docs/agents/voice-testing.md`.

// Ядро протоколу Gemini Live. Формат повідомлень перевірено на справжніх сесіях:
// див. tools/llm-eval/live_eval.py і записи в test/fixtures.
#include "live_core.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

#define INPUT_MIME "audio/pcm;rate=16000"

// ---------------------------------------------------------------- base64

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

size_t live_base64_encoded_size(size_t len)
{
    return (len + 2) / 3 * 4;
}

size_t live_base64_encode(char *out, const uint8_t *in, size_t len)
{
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < len) {
            v |= (uint32_t)in[i + 1] << 8;
        }
        if (i + 2 < len) {
            v |= in[i + 2];
        }
        out[o++] = B64[(v >> 18) & 63];
        out[o++] = B64[(v >> 12) & 63];
        out[o++] = i + 1 < len ? B64[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < len ? B64[v & 63] : '=';
    }
    out[o] = 0;
    return o;
}

static int b64_value(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

size_t live_base64_decode(uint8_t *out, const char *in, size_t len)
{
    if (len % 4 != 0) {
        return (size_t)-1;
    }
    size_t o = 0;
    for (size_t i = 0; i < len; i += 4) {
        int v[4];
        int pad = 0;
        for (int k = 0; k < 4; k++) {
            char c = in[i + k];
            if (c == '=' && i + 4 == len && k >= 2) {
                v[k] = 0;
                pad++;
            } else if (pad > 0 || (v[k] = b64_value(c)) < 0) {
                return (size_t)-1;   // символ після '=' або не з алфавіту
            }
        }
        uint32_t x = (uint32_t)v[0] << 18 | (uint32_t)v[1] << 12 | (uint32_t)v[2] << 6 | (uint32_t)v[3];
        out[o++] = (uint8_t)(x >> 16);
        if (pad < 2) {
            out[o++] = (uint8_t)(x >> 8);
        }
        if (pad < 1) {
            out[o++] = (uint8_t)x;
        }
    }
    return o;
}

// ---------------------------------------------------------------- повідомлення клієнта

char *live_build_setup(const live_setup_t *s)
{
    cJSON *decls = cJSON_Parse(s->function_declarations_json);
    if (!cJSON_IsArray(decls)) {
        cJSON_Delete(decls);
        return NULL;
    }
    char model[96];
    snprintf(model, sizeof model, "models/%s", s->model);

    cJSON *root = cJSON_CreateObject();
    cJSON *setup = cJSON_AddObjectToObject(root, "setup");
    cJSON_AddStringToObject(setup, "model", model);

    cJSON *gen = cJSON_AddObjectToObject(setup, "generationConfig");
    cJSON *modalities = cJSON_AddArrayToObject(gen, "responseModalities");
    cJSON_AddItemToArray(modalities, cJSON_CreateString("AUDIO"));
    cJSON *speech = cJSON_AddObjectToObject(gen, "speechConfig");
    cJSON *voice = cJSON_AddObjectToObject(cJSON_AddObjectToObject(speech, "voiceConfig"), "prebuiltVoiceConfig");
    cJSON_AddStringToObject(voice, "voiceName", s->voice);
    cJSON_AddStringToObject(speech, "languageCode", s->language);

    cJSON *parts = cJSON_AddArrayToObject(cJSON_AddObjectToObject(setup, "systemInstruction"), "parts");
    cJSON *text = cJSON_CreateObject();
    cJSON_AddStringToObject(text, "text", s->system_prompt);
    cJSON_AddItemToArray(parts, text);

    cJSON *tools = cJSON_AddArrayToObject(setup, "tools");
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddItemToObject(tool, "functionDeclarations", decls);
    cJSON_AddItemToArray(tools, tool);

    cJSON_AddObjectToObject(setup, "inputAudioTranscription");
    cJSON_AddObjectToObject(setup, "outputAudioTranscription");

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

static const char AUDIO_HEAD[] = "{\"realtimeInput\":{\"audio\":{\"data\":\"";
static const char AUDIO_TAIL[] = "\",\"mimeType\":\"" INPUT_MIME "\"}}}";

size_t live_audio_message_size(size_t pcm_len)
{
    return sizeof AUDIO_HEAD - 1 + live_base64_encoded_size(pcm_len) + sizeof AUDIO_TAIL;
}

size_t live_build_audio(char *out, size_t out_size, const uint8_t *pcm, size_t pcm_len)
{
    // Без cJSON: шматок на 100 мс іде десять разів на секунду, а base64 не містить
    // символів, які треба екранувати в JSON.
    if (out_size < live_audio_message_size(pcm_len)) {
        return 0;
    }
    size_t n = sizeof AUDIO_HEAD - 1;
    memcpy(out, AUDIO_HEAD, n);
    n += live_base64_encode(out + n, pcm, pcm_len);
    memcpy(out + n, AUDIO_TAIL, sizeof AUDIO_TAIL);
    return n + sizeof AUDIO_TAIL - 1;
}

char *live_build_tool_responses(const live_tool_result_t *results, size_t n)
{
    if (!results || n == 0) {
        return NULL;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *list = cJSON_AddArrayToObject(cJSON_AddObjectToObject(root, "toolResponse"), "functionResponses");
    for (size_t i = 0; i < n; i++) {
        cJSON *result = cJSON_Parse(results[i].result_json);
        if (!cJSON_IsObject(result)) {
            cJSON_Delete(result);
            cJSON_Delete(root);
            return NULL;
        }
        if (results[i].silent) {
            cJSON_DeleteItemFromObject(result, "scheduling");
            cJSON_AddStringToObject(result, "scheduling", "SILENT");
        }
        cJSON *one = cJSON_CreateObject();
        cJSON_AddStringToObject(one, "id", results[i].id);
        cJSON_AddStringToObject(one, "name", results[i].name);
        cJSON_AddItemToObject(one, "response", result);
        cJSON_AddItemToArray(list, one);
    }
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

char *live_build_tool_response(const char *id, const char *name, const char *result_json, bool silent)
{
    live_tool_result_t one = {id, name, result_json, silent};
    return live_build_tool_responses(&one, 1);
}

// ---------------------------------------------------------------- повідомлення сервера

void live_core_init(live_core_t *core, const char *function_declarations_json,
                    live_event_cb_t on_event, void *ctx)
{
    memset(core, 0, sizeof *core);
    core->on_event = on_event;
    core->ctx = ctx;
    cJSON *decls = function_declarations_json ? cJSON_Parse(function_declarations_json) : NULL;
    const cJSON *d;
    cJSON_ArrayForEach(d, decls) {
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(d, "name"));
        const char *behavior = cJSON_GetStringValue(cJSON_GetObjectItem(d, "behavior"));
        if (name && behavior && strcmp(behavior, "NON_BLOCKING") == 0 &&
            core->silent_count < LIVE_MAX_SILENT_FUNCTIONS && strlen(name) < LIVE_MAX_FUNCTION_NAME) {
            strcpy(core->silent[core->silent_count++], name);
        }
    }
    cJSON_Delete(decls);
}

static bool is_silent(const live_core_t *core, const char *name)
{
    for (int i = 0; i < core->silent_count; i++) {
        if (strcmp(core->silent[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static void emit(live_core_t *core, live_event_t *e)
{
    core->on_event(core->ctx, e);
}

static void emit_text(live_core_t *core, live_event_type_t type, const cJSON *holder)
{
    const char *text = cJSON_GetStringValue(cJSON_GetObjectItem(holder, "text"));
    if (text && *text) {
        live_event_t e = {.type = type, .text = {text}};
        emit(core, &e);
    }
}

static live_err_t handle_audio_parts(live_core_t *core, const cJSON *parts)
{
    const cJSON *part;
    cJSON_ArrayForEach(part, parts) {
        const char *data = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(part, "inlineData"), "data"));
        if (!data) {
            continue;
        }
        size_t len = strlen(data);
        uint8_t *pcm = malloc(len / 4 * 3 + 3);
        if (!pcm) {
            return LIVE_ERR_NO_MEM;
        }
        size_t n = live_base64_decode(pcm, data, len);
        if (n != (size_t)-1 && n > 0) {
            core->tool_turn = false;   // заговорила: цей хід — уже Відповідь
            core->audio_in_turn = true;
            live_event_t e = {.type = LIVE_EV_AUDIO, .audio = {pcm, n}};
            emit(core, &e);
        }
        free(pcm);
    }
    return LIVE_OK;
}

static bool valid_call(const cJSON *call)
{
    return cJSON_GetStringValue(cJSON_GetObjectItem(call, "id")) &&
           cJSON_GetStringValue(cJSON_GetObjectItem(call, "name"));
}

static live_err_t handle_tool_call(live_core_t *core, const cJSON *tool_call)
{
    const cJSON *calls = cJSON_GetObjectItem(tool_call, "functionCalls");
    const cJSON *call;
    // Спершу вся група: чи є в ній блокувальний виклик і який виклик останній.
    bool any_blocking = false;
    const cJSON *last = NULL;
    cJSON_ArrayForEach(call, calls) {
        if (valid_call(call)) {
            any_blocking |= !is_silent(core, cJSON_GetStringValue(cJSON_GetObjectItem(call, "name")));
            last = call;
        }
    }
    cJSON_ArrayForEach(call, calls) {
        if (!valid_call(call)) {
            continue;
        }
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(call, "id"));
        const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(call, "name"));
        const cJSON *args = cJSON_GetObjectItem(call, "args");
        char *args_json = args ? cJSON_PrintUnformatted(args) : NULL;
        if (args && !args_json) {
            return LIVE_ERR_NO_MEM;
        }
        bool silent = is_silent(core, name);
        // Після неблокувальної функції модель не починає новий хід, тож якщо вона вже
        // говорила, цей хід — Відповідь. Якщо ще ні, мова може прийти в наступному.
        if (!silent || !core->audio_in_turn) {
            core->tool_turn = true;
        }
        live_event_t e = {.type = LIVE_EV_TOOL_CALL,
                          .tool_call = {id, name, args_json ? args_json : "{}", silent,
                                        .respond = !silent || !any_blocking, .last = call == last}};
        emit(core, &e);
        free(args_json);
    }
    return LIVE_OK;
}

live_err_t live_core_handle_message(live_core_t *core, const char *json, size_t len)
{
    cJSON *msg = cJSON_ParseWithLength(json, len);
    if (!cJSON_IsObject(msg)) {
        cJSON_Delete(msg);
        return LIVE_ERR_JSON;
    }
    live_err_t err = LIVE_OK;

    if (cJSON_GetObjectItem(msg, "setupComplete")) {
        live_event_t e = {.type = LIVE_EV_SETUP_DONE};
        emit(core, &e);
    }

    const char *activity = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(msg, "voiceActivity"), "type"));
    if (activity && strcmp(activity, "ACTIVITY_START") == 0) {
        live_event_t e = {.type = LIVE_EV_SPEECH_STARTED};
        emit(core, &e);
    } else if (activity && strcmp(activity, "ACTIVITY_END") == 0) {
        live_event_t e = {.type = LIVE_EV_SPEECH_ENDED};
        emit(core, &e);
    }

    const cJSON *content = cJSON_GetObjectItem(msg, "serverContent");
    if (content) {
        emit_text(core, LIVE_EV_HEARD_TEXT, cJSON_GetObjectItem(content, "inputTranscription"));
        emit_text(core, LIVE_EV_SAID_TEXT, cJSON_GetObjectItem(content, "outputTranscription"));
        err = handle_audio_parts(core, cJSON_GetObjectItem(cJSON_GetObjectItem(content, "modelTurn"), "parts"));
    }

    const cJSON *tool_call = cJSON_GetObjectItem(msg, "toolCall");
    if (err == LIVE_OK && tool_call) {
        err = handle_tool_call(core, tool_call);
    }

    if (err == LIVE_OK && content && cJSON_IsTrue(cJSON_GetObjectItem(content, "turnComplete"))) {
        core->audio_in_turn = false;
        if (core->tool_turn) {
            core->tool_turn = false;   // мова прийде в наступному ході
        } else {
            live_event_t e = {.type = LIVE_EV_REPLY_DONE};
            emit(core, &e);
        }
    }

    cJSON_Delete(msg);
    return err;
}

// ---------------------------------------------------------------- закриття

static bool contains_ci(const char *haystack, const char *needle)
{
    if (!haystack) {
        return false;
    }
    size_t n = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < n && p[i] && tolower((unsigned char)p[i]) == needle[i]) {
            i++;
        }
        if (i == n) {
            return true;
        }
    }
    return false;
}

live_close_t live_classify_close(int code, const char *reason)
{
    if (code == 1000) {
        return LIVE_CLOSE_NORMAL;
    }
    if (code == 1008) {
        return LIVE_CLOSE_AUTH;
    }
    if (contains_ci(reason, "quota")) {
        return LIVE_CLOSE_QUOTA;
    }
    if (contains_ci(reason, "high demand") || contains_ci(reason, "overloaded") ||
        contains_ci(reason, "unavailable")) {
        return LIVE_CLOSE_OVERLOADED;
    }
    return LIVE_CLOSE_OTHER;
}

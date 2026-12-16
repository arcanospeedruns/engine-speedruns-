// replay.c — leitura do arquivo de entradas gravadas (ver replay.h).
#include "replay.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

static void err(SceneErrors *e, const char *path, const char *msg) {
    if (e->count >= MAX_ERRORS) { e->truncated = true; return; }
    snprintf(e->items[e->count].path, MAX_ERROR_TEXT, "%s", path);
    snprintf(e->items[e->count].message, MAX_ERROR_TEXT, "%s", msg);
    e->count++;
}

static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)size + 1);
    if (buf != NULL) buf[fread(buf, 1, (size_t)size, f)] = '\0';
    fclose(f);
    return buf;
}

static void parse_segment(const cJSON *seg, const char *path, ReplaySegment *out, SceneErrors *e) {
    char p[MAX_ERROR_TEXT];
    memset(out, 0, sizeof *out);
    if (!cJSON_IsObject(seg)) { err(e, path, "esperado objeto { \"ticks\": inteiro, \"hold\": [ações] }"); return; }

    const cJSON *item;
    cJSON_ArrayForEach(item, seg) {
        if (strcmp(item->string, "ticks") != 0 && strcmp(item->string, "hold") != 0) {
            snprintf(p, sizeof p, "%s.%s", path, item->string);
            err(e, p, "campo desconhecido; campos aceitos aqui: ticks, hold");
        }
    }

    const cJSON *ticks = cJSON_GetObjectItemCaseSensitive(seg, "ticks");
    snprintf(p, sizeof p, "%s.ticks", path);
    if (!cJSON_IsNumber(ticks) || !isfinite(ticks->valuedouble) || ticks->valuedouble < 1 ||
        ticks->valuedouble > 1e7 || ticks->valuedouble != floor(ticks->valuedouble)) {
        err(e, p, "esperado inteiro de 1 a 10000000");
    } else {
        out->ticks = (int)ticks->valuedouble;
    }

    const cJSON *hold = cJSON_GetObjectItemCaseSensitive(seg, "hold");
    snprintf(p, sizeof p, "%s.hold", path);
    if (!cJSON_IsArray(hold)) { err(e, p, "esperado array de ações, ex.: [\"right\"] ou []"); return; }
    int i = 0;
    cJSON_ArrayForEach(item, hold) {
        char ip[MAX_ERROR_TEXT];
        snprintf(ip, sizeof ip, "%s[%d]", p, i++);
        const char *a = cJSON_IsString(item) ? item->valuestring : "";
        if (strcmp(a, "left") == 0) out->hold.left = true;
        else if (strcmp(a, "right") == 0) out->hold.right = true;
        else if (strcmp(a, "up") == 0) out->hold.up = true;
        else if (strcmp(a, "down") == 0) out->hold.down = true;
        else err(e, ip, "ação desconhecida; ações válidas: left, right, up, down");
    }
}

bool replay_load(const char *file_path, Replay *out, SceneErrors *errors) {
    memset(out, 0, sizeof *out);
    char *text = read_all(file_path);
    if (text == NULL) { err(errors, "$", "não foi possível abrir o arquivo"); return false; }
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithOpts(text, &end, 1);
    free(text);
    if (!cJSON_IsObject(root)) {
        err(errors, "$", "JSON inválido ou raiz não é objeto");
        cJSON_Delete(root);
        return false;
    }

    const cJSON *key;
    cJSON_ArrayForEach(key, root) {
        if (strcmp(key->string, "format") && strcmp(key->string, "version") &&
            strcmp(key->string, "segments")) {
            char p[MAX_ERROR_TEXT];
            snprintf(p, sizeof p, "$.%s", key->string);
            err(errors, p, "campo desconhecido; campos aceitos aqui: format, version, segments");
        }
    }
    const cJSON *format = cJSON_GetObjectItemCaseSensitive(root, "format");
    if (!cJSON_IsString(format) || strcmp(format->valuestring, "engine-inputs") != 0)
        err(errors, "$.format", "esperado \"engine-inputs\"");
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    if (!cJSON_IsNumber(version) || version->valuedouble != 1)
        err(errors, "$.version", "esperado 1");

    const cJSON *segs = cJSON_GetObjectItemCaseSensitive(root, "segments");
    if (!cJSON_IsArray(segs)) {
        err(errors, "$.segments", "esperado array de segmentos");
    } else if (cJSON_GetArraySize(segs) > MAX_SEGMENTS) {
        err(errors, "$.segments", "segmentos demais (máximo 4096)");
    } else {
        const cJSON *seg;
        cJSON_ArrayForEach(seg, segs) {
            char p[MAX_ERROR_TEXT];
            snprintf(p, sizeof p, "$.segments[%d]", out->count);
            parse_segment(seg, p, &out->segments[out->count], errors);
            out->count++;
        }
    }
    cJSON_Delete(root);
    return errors->count == 0;
}

InputState replay_input_at(const Replay *r, long tick) {
    for (int i = 0; i < r->count; i++) {
        if (tick < r->segments[i].ticks) return r->segments[i].hold;
        tick -= r->segments[i].ticks;
    }
    return (InputState){0};
}

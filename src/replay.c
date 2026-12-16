// replay.c — leitura do arquivo de entradas gravadas (ver replay.h).
//
// Usa o mesmo validador da cena (json_check.c): chave repetida, campo
// desconhecido, tipo errado e JSON quebrado (com linha e coluna) viram erro
// no mesmo formato.
#include "replay.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"

static void parse_hold(const cJSON *seg, const char *path, const Scene *scene, uint32_t *hold,
                       JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "hold");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(seg, "hold");
    if (list == NULL) {
        jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado array de ações, "
                 "ex.: [\"%s\"] ou []", scene->action_count ? scene->actions[0].name : "acao");
        return;
    }
    if (!cJSON_IsArray(list)) {
        jc_error(e, p, "wrong_type", "esperado array de ações, ex.: [\"%s\"] ou [], veio %s",
                 scene->action_count ? scene->actions[0].name : "acao", jc_type_name(list));
        return;
    }
    const char *names[MAX_ACTIONS];
    for (int i = 0; i < scene->action_count; i++) names[i] = scene->actions[i].name;
    char valid[MAX_ERROR_TEXT];
    jc_join(valid, sizeof valid, names, scene->action_count);

    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, p, i++);
        if (!cJSON_IsString(item)) {
            jc_error(e, ip, "wrong_type", "esperado texto com o nome da ação, veio %s",
                     jc_type_name(item));
            continue;
        }
        int a = scene_find_action(scene, item->valuestring);
        if (a < 0) {
            const char *best = jc_closest(item->valuestring, names, scene->action_count);
            if (best != NULL) {
                jc_error(e, ip, "unknown_action", "ação desconhecida \"%s\"; você quis dizer "
                         "\"%s\"? ações válidas: %s", item->valuestring, best, valid);
            } else {
                jc_error(e, ip, "unknown_action", "ação desconhecida \"%s\"; ações válidas: %s",
                         item->valuestring, valid);
            }
        } else if (*hold & (1u << a)) {
            // Repetir não muda nada, mas costuma ser engano (ex.: queria
            // "left" e escreveu "right" duas vezes). Melhor avisar.
            jc_error(e, ip, "duplicate_value", "ação \"%s\" repetida neste segmento",
                     item->valuestring);
        }
        if (a >= 0) *hold |= 1u << a;
    }
}

static void parse_segment(const cJSON *seg, const char *path, const Scene *scene, ReplaySegment *out,
                          JsonErrors *e) {
    memset(out, 0, sizeof *out);
    if (!cJSON_IsObject(seg)) {
        jc_error(e, path, "wrong_type",
                 "esperado objeto { \"ticks\": inteiro, \"hold\": [ações] }, veio %s",
                 jc_type_name(seg));
        return;
    }
    static const char *const keys[] = {"ticks", "hold", NULL};
    jc_check_keys(seg, path, keys, e);

    long long ticks;
    if (jc_read_int_range(seg, "ticks", path, true, 0, 1, MAX_SEGMENT_TICKS, &ticks, e))
        out->ticks = (int)ticks;
    parse_hold(seg, path, scene, &out->hold, e);
}

bool replay_load(const char *file_path, const Scene *scene, Replay *out, JsonErrors *errors) {
    memset(out, 0, sizeof *out);
    memset(errors, 0, sizeof *errors);

    cJSON *root = jc_parse_file(file_path, errors);
    if (root == NULL) return false;
    if (!cJSON_IsObject(root)) {
        jc_error(errors, "$", "wrong_type", "esperado objeto na raiz, veio %s", jc_type_name(root));
        cJSON_Delete(root);
        return false;
    }

    static const char *const keys[] = {"format", "version", "segments", NULL};
    jc_check_keys(root, "$", keys, errors);

    char format[64];
    if (jc_read_string(root, "format", "$", true, "", format, sizeof format, errors) &&
        strcmp(format, REPLAY_FORMAT_NAME) != 0) {
        jc_error(errors, "$.format", "invalid_value", "esperado \"%s\", veio \"%s\"",
                 REPLAY_FORMAT_NAME, format);
    }
    long long version;
    jc_read_int_range(root, "version", "$", true, 0, REPLAY_FORMAT_VERSION, REPLAY_FORMAT_VERSION,
                      &version, errors);

    const cJSON *segs = cJSON_GetObjectItemCaseSensitive(root, "segments");
    if (segs == NULL) {
        jc_error(errors, "$.segments", "missing_field",
                 "campo obrigatório ausente; esperado array de segmentos");
    } else if (!cJSON_IsArray(segs)) {
        jc_error(errors, "$.segments", "wrong_type", "esperado array de segmentos, veio %s",
                 jc_type_name(segs));
    } else if (cJSON_GetArraySize(segs) > MAX_SEGMENTS) {
        jc_error(errors, "$.segments", "too_many", "segmentos demais (máximo %d)", MAX_SEGMENTS);
    } else {
        const cJSON *seg;
        cJSON_ArrayForEach(seg, segs) {
            char p[MAX_ERROR_TEXT];
            jc_index_path(p, sizeof p, "$.segments", out->count);
            parse_segment(seg, p, scene, &out->segments[out->count], errors);
            out->count++;
        }
    }
    cJSON_Delete(root);
    return errors->count == 0;
}

uint32_t replay_input_at(const Replay *r, long long tick) {
    for (int i = 0; i < r->count; i++) {
        if (tick < r->segments[i].ticks) return r->segments[i].hold;
        tick -= r->segments[i].ticks;
    }
    return 0;
}

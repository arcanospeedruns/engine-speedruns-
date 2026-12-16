// scene.c — lê o JSON da cena, valida e preenche a struct Scene.
//
// As regras gerais (campo desconhecido, chave repetida, tipo e faixa de
// cada valor) ficam em json_check.c, que o replay também usa. Aqui ficam
// as partes comuns às duas versões do formato (raiz, window, sprites) e a
// versão 1 inteira. A versão 2 está em scene_v2.c.
//
// Versão 1 -> modelo da versão 2: uma cena v1 vira, na leitura, uma cena
// do modelo novo equivalente. Cada entidade ganha o componente sprite, e
// "input" vira o comportamento interno BEHAVIOR_V1_INPUT. As ações "left",
// "right", "up" e "down" são criadas sozinhas (setas e WASD), que são os
// nomes que os replays da v1 já usavam. Assim o resto da engine só conhece
// um modelo.
// Os erros são acumulados: a gente mostra todos de uma vez, não só o
// primeiro, para que a correção aconteça numa rodada só.
#include "scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "json_check.h"
#include "raylib.h"          // só os códigos de tecla (KEY_*) das ações da v1
#include "scene_internal.h"

// ---------------------------------------------------------------------------
// Leitores que convertem para os tipos da cena (int, float, cor)
// ---------------------------------------------------------------------------

void sc_read_int(const cJSON *obj, const char *key, const char *path, bool required,
                 int fallback, int min, int max, int *out, JsonErrors *e) {
    long long v;
    jc_read_int_range(obj, key, path, required, fallback, min, max, &v, e);
    *out = (int)v;  // jc_read_int_range garante que cabe (ou devolve o padrão)
}

bool sc_read_float(const cJSON *obj, const char *key, const char *path, bool required,
                   float fallback, double min, double max, float *out, JsonErrors *e) {
    double v;
    bool ok = jc_read_number(obj, key, path, required, fallback, min, max, &v, e);
    *out = (float)v;
    return ok;
}

bool sc_read_pair(const cJSON *obj, const char *key, const char *path, bool required,
                  const char *shape, float *a, float *b, JsonErrors *e) {
    double v[2] = {*a, *b};  // padrão: o valor que já estava
    bool ok = jc_read_numbers(obj, key, path, required, 2, v, NUMBER_LIMIT, v, shape, e);
    *a = (float)v[0];
    *b = (float)v[1];
    return ok;
}

void sc_read_color(const cJSON *obj, const char *key, const char *path, SceneColor fallback,
                   SceneColor *out, JsonErrors *e) {
    unsigned char c[4] = {fallback.r, fallback.g, fallback.b, fallback.a};
    jc_read_color(obj, key, path, c, e);
    *out = (SceneColor){c[0], c[1], c[2], c[3]};
}

const cJSON *sc_get_object(const cJSON *obj, const char *key, const char *path, bool required,
                           const char *hint, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) {
        if (required) jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado %s", hint);
        return NULL;
    }
    if (!cJSON_IsObject(v)) {
        jc_error(e, p, "wrong_type", "esperado %s, veio %s", hint, jc_type_name(v));
        return NULL;
    }
    return v;
}

// ---------------------------------------------------------------------------
// Arquivos de imagem
// ---------------------------------------------------------------------------

// "Existe e dá para ler". Ler 1 byte também descarta diretórios, que em
// alguns sistemas o fopen aceita abrir.
static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return false;
    char byte;
    bool ok = fread(&byte, 1, 1, f) == 1;
    fclose(f);
    return ok;
}

// Caminhos de imagem são relativos à pasta onde está o arquivo da cena.
// Aceita "/" e "\\" (Windows) como separador. Devolve false se o caminho
// resultante não cabe em `n` bytes: cortar o caminho em silêncio faria a
// engine procurar outro arquivo, então isso é erro.
static bool resolve_path(char *out, size_t n, const char *scene_file, const char *rel) {
    bool absolute = rel[0] == '/' || rel[0] == '\\' || (rel[0] && rel[1] == ':');
    const char *slash = strrchr(scene_file, '/');
    const char *back = strrchr(scene_file, '\\');
    if (back != NULL && (slash == NULL || back > slash)) slash = back;
    int written;
    if (absolute || slash == NULL) {
        written = snprintf(out, n, "%s", rel);
    } else {
        int dir_len = (int)(slash - scene_file);
        written = snprintf(out, n, "%.*s/%s", dir_len, scene_file, rel);
    }
    return written >= 0 && (size_t)written < n;
}

// ---------------------------------------------------------------------------
// Partes da cena
// ---------------------------------------------------------------------------

static void parse_window(const cJSON *root, Scene *s, JsonErrors *e) {
    const char *path = "$.window";
    const cJSON *w = sc_get_object(root, "window", "$", true, "objeto", e);
    if (w == NULL) return;
    static const char *const keys[] = {"width", "height", "title", "background", NULL};
    jc_check_keys(w, path, keys, e);
    sc_read_int(w, "width", path, true, 800, 64, 8192, &s->width, e);
    sc_read_int(w, "height", path, true, 450, 64, 8192, &s->height, e);
    jc_read_string(w, "title", path, false, "engine", s->title, sizeof s->title, e);
    sc_read_color(w, "background", path, (SceneColor){0, 0, 0, 255}, &s->background, e);
}

static void parse_sprites(const cJSON *root, const char *scene_file, Scene *s, JsonErrors *e) {
    const char *path = "$.sprites";
    const cJSON *sprites = cJSON_GetObjectItemCaseSensitive(root, "sprites");
    if (sprites == NULL) return;  // cena sem imagens é válida (mas nada será desenhado)
    if (!cJSON_IsObject(sprites)) {
        jc_error(e, path, "wrong_type", "esperado objeto { \"nome\": \"arquivo.png\" }, veio %s",
                 jc_type_name(sprites));
        return;
    }
    jc_check_duplicates(sprites, path, e);
    const cJSON *item;
    cJSON_ArrayForEach(item, sprites) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, item->string);
        if (item->string[0] == '\0') {
            jc_error(e, p, "empty_value", "nome de sprite vazio");
            continue;
        }
        if (s->sprite_count >= MAX_SPRITES) {
            jc_error(e, p, "too_many", "sprites demais (máximo %d)", MAX_SPRITES);
            return;
        }
        if (!cJSON_IsString(item)) {
            jc_error(e, p, "wrong_type", "esperado texto com o caminho da imagem, veio %s",
                     jc_type_name(item));
            continue;
        }
        if (strlen(item->string) >= MAX_NAME) {
            jc_error(e, p, "too_long", "nome longo demais (máximo %d caracteres)", MAX_NAME - 1);
            continue;
        }
        SpriteDef *def = &s->sprites[s->sprite_count];
        snprintf(def->name, sizeof def->name, "%s", item->string);
        if (!resolve_path(def->path, sizeof def->path, scene_file, item->valuestring)) {
            jc_error(e, p, "path_too_long",
                     "caminho da imagem longo demais depois de juntar com a pasta da cena "
                     "(máximo %d caracteres)", MAX_PATH_LEN - 1);
        } else if (!file_exists(def->path)) {
            jc_error(e, p, "file_not_found", "arquivo de imagem não encontrado: %s", def->path);
        }
        // Registra o nome mesmo com erro, para as entidades que usam este
        // sprite não gerarem um segundo erro ("não declarado") enganoso.
        s->sprite_count++;
    }
}

int sc_find_sprite(const Scene *s, const char *name) {
    for (int i = 0; i < s->sprite_count; i++) {
        if (strcmp(s->sprites[i].name, name) == 0) return i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Versão 1
// ---------------------------------------------------------------------------

static void parse_entity_v1(const cJSON *obj, const char *path, Scene *s, Entity *ent,
                            JsonErrors *e) {
    static const char *const keys[] = {"id", "sprite", "position", "velocity", "scale",
                                       "rotation", "tint", "input", NULL};
    jc_check_keys(obj, path, keys, e);
    char p[MAX_ERROR_TEXT];

    if (jc_read_string(obj, "id", path, true, "", ent->id, sizeof ent->id, e) &&
        ent->id[0] == '\0') {
        jc_child_path(p, sizeof p, path, "id");
        jc_error(e, p, "empty_value", "id vazio; use um nome como \"jogador\"");
    }

    char sprite_name[MAX_NAME];
    ent->has_sprite = true;
    if (jc_read_string(obj, "sprite", path, true, "", sprite_name, sizeof sprite_name, e)) {
        ent->sprite = sc_find_sprite(s, sprite_name);
        if (ent->sprite < 0) {
            jc_child_path(p, sizeof p, path, "sprite");
            jc_error(e, p, "unknown_reference", "sprite \"%s\" não foi declarado em $.sprites",
                     sprite_name);
        }
    }

    sc_read_pair(obj, "position", path, true, "[x, y]", &ent->x, &ent->y, e);
    sc_read_pair(obj, "velocity", path, false, "[vx, vy]", &ent->vx, &ent->vy, e);
    sc_read_float(obj, "scale", path, false, 1.0f, 0.001, 1000.0, &ent->scale, e);
    sc_read_float(obj, "rotation", path, false, 0.0f, -360000.0, 360000.0, &ent->sprite_rotation, e);
    sc_read_color(obj, "tint", path, (SceneColor){255, 255, 255, 255}, &ent->tint, e);

    // "input": { "speed": 200 } — setas/WASD movem a entidade. Vira o
    // comportamento interno v1_input, que usa as ações left/right/up/down.
    const cJSON *input = sc_get_object(obj, "input", path, false,
                                       "objeto { \"speed\": número }", e);
    if (input != NULL) {
        jc_child_path(p, sizeof p, path, "input");
        static const char *const input_keys[] = {"speed", NULL};
        jc_check_keys(input, p, input_keys, e);
        Behavior *b = &ent->behaviors[0];
        memset(b, 0, sizeof *b);
        b->kind = BEHAVIOR_V1_INPUT;
        if (sc_read_float(input, "speed", p, true, 0, 0.0, 1e6, &b->speed, e))
            ent->behavior_count = 1;
    }
}

static void parse_entities_v1(const cJSON *root, Scene *s, JsonErrors *e) {
    const char *path = "$.entities";
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "entities");
    if (list == NULL) {
        jc_error(e, path, "missing_field", "campo obrigatório ausente; esperado array");
        return;
    }
    if (!cJSON_IsArray(list)) {
        jc_error(e, path, "wrong_type", "esperado array, veio %s", jc_type_name(list));
        return;
    }
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char p[MAX_ERROR_TEXT];
        jc_index_path(p, sizeof p, path, i);
        if (s->entity_count >= MAX_SCENE_ENTITIES) {
            jc_error(e, p, "too_many", "entidades demais (máximo %d)", MAX_SCENE_ENTITIES);
            return;
        }
        if (!cJSON_IsObject(item)) {
            jc_error(e, p, "wrong_type", "esperado objeto, veio %s", jc_type_name(item));
        } else {
            Entity *ent = &s->entities[s->entity_count];
            memset(ent, 0, sizeof *ent);
            ent->visible = true;
            parse_entity_v1(item, p, s, ent, e);
            // id repetido é erro: o id é como a cena (e a IA) se refere à entidade.
            for (int j = 0; j < s->entity_count; j++) {
                if (ent->id[0] && strcmp(s->entities[j].id, ent->id) == 0) {
                    char ip[MAX_ERROR_TEXT];
                    jc_child_path(ip, sizeof ip, p, "id");
                    jc_error(e, ip, "duplicate_id", "id \"%s\" repetido (já usado em $.entities[%d])",
                             ent->id, j);
                }
            }
            s->entity_count++;
        }
        i++;
    }
}

// Ações fixas da versão 1, na ordem em que os replays antigos as listavam.
static void add_v1_actions(Scene *s) {
    static const struct { const char *name; int keys[2]; } v1[] = {
        {"left", {KEY_LEFT, KEY_A}}, {"right", {KEY_RIGHT, KEY_D}},
        {"up", {KEY_UP, KEY_W}},     {"down", {KEY_DOWN, KEY_S}},
    };
    for (int i = 0; i < 4; i++) {
        ActionDef *a = &s->actions[i];
        snprintf(a->name, sizeof a->name, "%s", v1[i].name);
        a->key_count = 2;
        a->keys[0] = v1[i].keys[0];
        a->keys[1] = v1[i].keys[1];
    }
    s->action_count = 4;
}

int scene_find_action(const Scene *s, const char *name) {
    for (int i = 0; i < s->action_count; i++) {
        if (strcmp(s->actions[i].name, name) == 0) return i;
    }
    return -1;
}

int scene_find_var(const Scene *s, const char *name) {
    for (int i = 0; i < s->var_count; i++) {
        if (strcmp(s->vars[i].name, name) == 0) return i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Entrada pública
// ---------------------------------------------------------------------------

bool scene_load(const char *file_path, Scene *out, JsonErrors *errors) {
    memset(out, 0, sizeof *out);
    memset(errors, 0, sizeof *errors);

    cJSON *root = jc_parse_file(file_path, errors);
    if (root == NULL) return false;

    if (!cJSON_IsObject(root)) {
        jc_error(errors, "$", "wrong_type", "esperado objeto na raiz, veio %s", jc_type_name(root));
        cJSON_Delete(root);
        return false;
    }

    // "format" e "version" deixam claro o que o arquivo é, e permitem mudar o
    // formato sem quebrar cenas antigas em silêncio. A versão é lida
    // primeiro porque decide quais campos existem.
    char format[MAX_NAME];
    if (jc_read_string(root, "format", "$", true, "", format, sizeof format, errors) &&
        strcmp(format, SCENE_FORMAT_NAME) != 0) {
        jc_error(errors, "$.format", "invalid_value", "esperado \"%s\", veio \"%s\"",
                 SCENE_FORMAT_NAME, format);
    }
    long long version;
    bool version_ok = jc_read_int_range(root, "version", "$", true, 0, SCENE_VERSION_MIN,
                                        SCENE_VERSION_MAX, &version, errors);
    out->version = (int)version;

    static const char *const keys_v1[] = {"format", "version", "tick_rate", "window", "sprites",
                                          "entities", NULL};
    static const char *const keys_v2[] = {"format", "version", "tick_rate", "seed", "window",
                                          "sprites", "actions", "vars", "states", "prefabs",
                                          "entities", "rules", "camera", NULL};
    if (version_ok) jc_check_keys(root, "$", version == 1 ? keys_v1 : keys_v2, errors);

    sc_read_int(root, "tick_rate", "$", false, 60, 1, 1000, &out->tick_rate, errors);
    parse_window(root, out, errors);
    parse_sprites(root, file_path, out, errors);  // antes das entidades, que se referem a eles
    if (version_ok && version == 1) {
        add_v1_actions(out);
        parse_entities_v1(root, out, errors);
    } else if (version_ok) {
        sc_parse_v2(root, out, errors);
    }

    cJSON_Delete(root);
    return errors->count == 0;
}

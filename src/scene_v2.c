// scene_v2.c — partes da cena que só existem na versão 2: seed, actions,
// vars, prefabs, entidades com componentes, comportamentos e regras.
//
// Ordem de leitura (cada parte só se refere às anteriores):
//   actions, vars -> prefabs -> entities -> rules
// As tags não têm lista própria: uma tag passa a existir quando alguma
// entidade ou prefab a usa. As regras só podem citar tags que existem.
//
// Toda referência por nome (ação, variável, tag, prefab, id, tecla) é
// conferida aqui, antes de o jogo rodar. Nome errado vira unknown_reference
// com a sugestão mais parecida ("você quis dizer ...?").
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "json_check.h"
#include "keys.h"
#include "scene.h"
#include "scene_internal.h"

// Listas de nomes para as sugestões dos erros. Ficam em variáveis estáticas
// porque podem ser grandes (até MAX_SCENE_ENTITIES ids).
static const char *names_buf[MAX_SCENE_ENTITIES + 8];

// ---------------------------------------------------------------------------
// Ajudantes
// ---------------------------------------------------------------------------

// Nome declarado como chave de objeto ("actions", "vars", "prefabs"):
// não pode ser vazio, longo demais nem ter '#' (reservado aos ids gerados
// por spawn, como "bala#3").
static bool check_name(const char *name, const char *path, const char *what, JsonErrors *e) {
    if (name[0] == '\0') {
        jc_error(e, path, "empty_value", "nome de %s vazio", what);
        return false;
    }
    if (strlen(name) >= MAX_NAME) {
        jc_error(e, path, "too_long", "nome longo demais (máximo %d caracteres)", MAX_NAME - 1);
        return false;
    }
    if (strchr(name, '#') != NULL) {
        jc_error(e, path, "invalid_value", "o caractere '#' é reservado aos ids criados por spawn");
        return false;
    }
    return true;
}

// Texto obrigatório que é um nome (não vazio).
static bool read_name(const cJSON *obj, const char *key, const char *path, char *out,
                      JsonErrors *e) {
    if (!jc_read_string(obj, key, path, true, "", out, MAX_NAME, e)) return false;
    if (out[0] == '\0') {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, key);
        jc_error(e, p, "empty_value", "texto vazio; esperado um nome");
        return false;
    }
    return true;
}

// Par de números positivos, como tamanho [w, h].
static bool read_size(const cJSON *obj, const char *key, const char *path, bool required,
                      float *w, float *h, JsonErrors *e) {
    if (!sc_read_pair(obj, key, path, required, "[largura, altura]", w, h, e)) return false;
    if (cJSON_GetObjectItemCaseSensitive(obj, key) == NULL) return true;
    if (*w <= 0 || *h <= 0) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, key);
        jc_error(e, p, "out_of_range", "largura e altura precisam ser maiores que 0");
        return false;
    }
    return true;
}

// Faixa [min, max] (usada por random_velocity e random_offset).
static bool read_range(const cJSON *obj, const char *key, const char *path, bool required,
                       float out[2], JsonErrors *e) {
    if (!sc_read_pair(obj, key, path, required, "[mínimo, máximo]", &out[0], &out[1], e))
        return false;
    if (out[0] > out[1]) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, key);
        jc_error(e, p, "invalid_value", "mínimo %g maior que máximo %g", (double)out[0],
                 (double)out[1]);
        return false;
    }
    return true;
}

// Objeto com exatamente uma chave, que escolhe o tipo: {"axis_move": {...}}.
// Devolve o índice da chave em `names` (terminada em NULL), ou -1 com erro.
// `value` recebe o valor da chave.
static int single_key(const cJSON *obj, const char *path, const char *what,
                      const char *const *names, const cJSON **value, JsonErrors *e) {
    if (!cJSON_IsObject(obj) || cJSON_GetArraySize(obj) != 1) {
        char list[MAX_ERROR_TEXT];
        int n = 0;
        while (names[n]) n++;
        jc_join(list, sizeof list, names, n);
        jc_error(e, path, "wrong_type", "esperado objeto com exatamente uma chave (o tipo de %s: %s), "
                 "veio %s", what, list, cJSON_IsObject(obj) ? "objeto com outro número de chaves"
                                                           : jc_type_name(obj));
        return -1;
    }
    jc_check_keys(obj, path, names, e);
    *value = obj->child;
    for (int i = 0; names[i]; i++) {
        if (strcmp(obj->child->string, names[i]) == 0) return i;
    }
    return -1;
}

static int find_tag(const Scene *s, const char *name) {
    for (int i = 0; i < s->tag_count; i++) {
        if (strcmp(s->tags[i], name) == 0) return i;
    }
    return -1;
}

static int find_prefab(const Scene *s, const char *name) {
    for (int i = 0; i < s->prefab_count; i++) {
        if (strcmp(s->prefabs[i].name, name) == 0) return i;
    }
    return -1;
}

static int find_entity(const Scene *s, const char *id) {
    for (int i = 0; i < s->entity_count; i++) {
        if (strcmp(s->entities[i].id, id) == 0) return i;
    }
    return -1;
}

// Erros unknown_reference de cada tipo, com a lista certa de sugestões.
static void unknown_action(const Scene *s, const char *path, const char *name, JsonErrors *e) {
    for (int i = 0; i < s->action_count; i++) names_buf[i] = s->actions[i].name;
    jc_unknown_reference(e, path, "ação", name, "declare em $.actions", names_buf, s->action_count);
}

static void unknown_var(const Scene *s, const char *path, const char *name, JsonErrors *e) {
    for (int i = 0; i < s->var_count; i++) names_buf[i] = s->vars[i].name;
    jc_unknown_reference(e, path, "variável", name, "declare em $.vars", names_buf, s->var_count);
}

static void unknown_tag(const Scene *s, const char *path, const char *name, JsonErrors *e) {
    for (int i = 0; i < s->tag_count; i++) names_buf[i] = s->tags[i];
    jc_unknown_reference(e, path, "tag", name, "use a tag em \"tags\" de alguma entidade ou prefab",
                         names_buf, s->tag_count);
}

static void unknown_prefab(const Scene *s, const char *path, const char *name, JsonErrors *e) {
    for (int i = 0; i < s->prefab_count; i++) names_buf[i] = s->prefabs[i].name;
    jc_unknown_reference(e, path, "prefab", name, "declare em $.prefabs", names_buf,
                         s->prefab_count);
}

// Lê um nome de ação (texto) e devolve o índice, ou -1 com erro.
static int read_action_ref(const cJSON *obj, const char *key, const char *path, const Scene *s,
                           JsonErrors *e) {
    char name[MAX_NAME];
    if (!read_name(obj, key, path, name, e)) return -1;
    int idx = scene_find_action(s, name);
    if (idx < 0) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, key);
        unknown_action(s, p, name, e);
    }
    return idx;
}

static int read_var_ref(const cJSON *obj, const char *key, const char *path, const Scene *s,
                        JsonErrors *e) {
    char name[MAX_NAME];
    if (!read_name(obj, key, path, name, e)) return -1;
    int idx = scene_find_var(s, name);
    if (idx < 0) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, key);
        unknown_var(s, p, name, e);
    }
    return idx;
}

// Nome de borda -> bit SIDE_*. "any" só vale onde `allow_any`.
static unsigned side_from_name(const char *name, bool allow_any) {
    if (strcmp(name, "left") == 0) return SIDE_LEFT;
    if (strcmp(name, "right") == 0) return SIDE_RIGHT;
    if (strcmp(name, "top") == 0) return SIDE_TOP;
    if (strcmp(name, "bottom") == 0) return SIDE_BOTTOM;
    if (allow_any && strcmp(name, "any") == 0) return SIDE_ANY;
    return 0;
}

// ---------------------------------------------------------------------------
// seed, actions, vars
// ---------------------------------------------------------------------------

static void parse_actions(const cJSON *root, Scene *s, JsonErrors *e) {
    const char *path = "$.actions";
    const cJSON *actions = sc_get_object(root, "actions", "$", false,
                                         "objeto { \"nome\": [\"KEY_W\", ...] }", e);
    if (actions == NULL) return;
    jc_check_duplicates(actions, path, e);
    const cJSON *item;
    cJSON_ArrayForEach(item, actions) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, item->string);
        if (!check_name(item->string, p, "ação", e)) continue;
        if (s->action_count >= MAX_ACTIONS) {
            jc_error(e, p, "too_many", "ações demais (máximo %d)", MAX_ACTIONS);
            return;
        }
        ActionDef *a = &s->actions[s->action_count++];
        snprintf(a->name, sizeof a->name, "%s", item->string);
        int n = cJSON_IsArray(item) ? cJSON_GetArraySize(item) : -1;
        if (n < 1 || n > MAX_KEYS_PER_ACTION) {
            jc_error(e, p, "wrong_type", "esperado array com 1 a %d nomes de tecla, ex.: "
                     "[\"KEY_W\", \"KEY_UP\"], veio %s", MAX_KEYS_PER_ACTION,
                     cJSON_IsArray(item) ? "array com outro número de itens" : jc_type_name(item));
            continue;
        }
        int k = 0;
        const cJSON *key;
        cJSON_ArrayForEach(key, item) {
            char kp[MAX_ERROR_TEXT];
            jc_index_path(kp, sizeof kp, p, k++);
            if (!cJSON_IsString(key)) {
                jc_error(e, kp, "wrong_type", "esperado nome de tecla, ex.: \"KEY_W\", veio %s",
                         jc_type_name(key));
                continue;
            }
            int code = key_from_name(key->valuestring);
            if (code < 0) {
                for (int i = 0; i < key_count(); i++) names_buf[i] = key_name(i);
                jc_unknown_reference(e, kp, "tecla", key->valuestring,
                                     "nomes da raylib, como KEY_W, KEY_UP, KEY_SPACE",
                                     names_buf, key_count());
                continue;
            }
            a->keys[a->key_count++] = code;
        }
    }
}

static void parse_vars(const cJSON *root, Scene *s, JsonErrors *e) {
    const char *path = "$.vars";
    const cJSON *vars = sc_get_object(root, "vars", "$", false, "objeto { \"nome\": número }", e);
    if (vars == NULL) return;
    jc_check_duplicates(vars, path, e);
    const cJSON *item;
    cJSON_ArrayForEach(item, vars) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, item->string);
        if (!check_name(item->string, p, "variável", e)) continue;
        if (s->var_count >= MAX_VARS) {
            jc_error(e, p, "too_many", "variáveis demais (máximo %d)", MAX_VARS);
            return;
        }
        VarDef *v = &s->vars[s->var_count++];
        snprintf(v->name, sizeof v->name, "%s", item->string);
        jc_read_number(vars, item->string, path, true, 0, -VAR_LIMIT, VAR_LIMIT, &v->initial, e);
    }
}

// ---------------------------------------------------------------------------
// Componentes de entidade/prefab
// ---------------------------------------------------------------------------

static void parse_tags(const cJSON *obj, const char *path, Scene *s, Entity *ent, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "tags");
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(obj, "tags");
    if (list == NULL) return;
    if (!cJSON_IsArray(list)) {
        jc_error(e, p, "wrong_type", "esperado array de textos, ex.: [\"bola\"], veio %s",
                 jc_type_name(list));
        return;
    }
    ent->tags = 0;  // sobrescreve a lista do prefab inteira
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, p, i++);
        if (!cJSON_IsString(item)) {
            jc_error(e, ip, "wrong_type", "esperado texto, veio %s", jc_type_name(item));
            continue;
        }
        if (!check_name(item->valuestring, ip, "tag", e)) continue;
        int t = find_tag(s, item->valuestring);
        if (t < 0) {
            if (s->tag_count >= MAX_TAGS) {
                jc_error(e, ip, "too_many", "tags diferentes demais na cena (máximo %d)", MAX_TAGS);
                continue;
            }
            t = s->tag_count++;
            snprintf(s->tags[t], MAX_NAME, "%s", item->valuestring);
        }
        if (ent->tags & (1u << t)) {
            jc_error(e, ip, "duplicate_value", "tag \"%s\" repetida", item->valuestring);
        }
        ent->tags |= 1u << t;
    }
}

static void parse_shape(const cJSON *obj, const char *path, Entity *ent, JsonErrors *e) {
    const cJSON *shape = sc_get_object(obj, "shape", path, false,
                                       "objeto { \"rect\": [w, h] } ou { \"circle\": raio }", e);
    if (shape == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "shape");
    static const char *const keys[] = {"rect", "circle", "color", NULL};
    jc_check_keys(shape, p, keys, e);
    bool has_rect = cJSON_GetObjectItemCaseSensitive(shape, "rect") != NULL;
    bool has_circle = cJSON_GetObjectItemCaseSensitive(shape, "circle") != NULL;
    if (has_rect == has_circle) {
        jc_error(e, p, has_rect ? "invalid_value" : "missing_field",
                 "use exatamente um de \"rect\": [w, h] ou \"circle\": raio");
        return;
    }
    ent->shape_color = (SceneColor){255, 255, 255, 255};
    if (has_rect) {
        ent->shape = SHAPE_RECT;
        read_size(shape, "rect", p, true, &ent->shape_w, &ent->shape_h, e);
    } else {
        ent->shape = SHAPE_CIRCLE;
        sc_read_float(shape, "circle", p, true, 1, 0.001, NUMBER_LIMIT, &ent->radius, e);
    }
    sc_read_color(shape, "color", p, ent->shape_color, &ent->shape_color, e);
}

static void parse_sprite(const cJSON *obj, const char *path, const Scene *s, Entity *ent,
                         JsonErrors *e) {
    const cJSON *sp = sc_get_object(obj, "sprite", path, false,
                                    "objeto { \"image\": \"nome\", \"scale\": número }", e);
    if (sp == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "sprite");
    static const char *const keys[] = {"image", "scale", "rotation", "tint", NULL};
    jc_check_keys(sp, p, keys, e);
    ent->has_sprite = true;
    ent->sprite = 0;
    char name[MAX_NAME];
    if (read_name(sp, "image", p, name, e)) {
        ent->sprite = sc_find_sprite(s, name);
        if (ent->sprite < 0) {
            char ip[MAX_ERROR_TEXT];
            jc_child_path(ip, sizeof ip, p, "image");
            for (int i = 0; i < s->sprite_count; i++) names_buf[i] = s->sprites[i].name;
            jc_unknown_reference(e, ip, "sprite", name, "declare em $.sprites", names_buf,
                                 s->sprite_count);
            ent->sprite = 0;
        }
    }
    sc_read_float(sp, "scale", p, false, 1.0f, 0.001, 1000.0, &ent->scale, e);
    sc_read_float(sp, "rotation", p, false, 0.0f, -360000.0, 360000.0, &ent->rotation, e);
    sc_read_color(sp, "tint", p, (SceneColor){255, 255, 255, 255}, &ent->tint, e);
}

// Confere o modelo de texto: cada "{nome}" tem que ser uma variável.
// Chaves soltas ("{" sem "}" ou "}" sem "{") são erro.
static void check_text_template(const char *text, const char *path, const Scene *s,
                                JsonErrors *e) {
    for (const char *c = text; *c; c++) {
        if (*c == '}') {
            jc_error(e, path, "invalid_value", "\"}\" sem \"{\" antes; chaves só servem para {variável}");
            return;
        }
        if (*c != '{') continue;
        const char *close = strchr(c, '}');
        if (close == NULL) {
            jc_error(e, path, "invalid_value", "\"{\" sem \"}\" depois; use {nome_da_variável}");
            return;
        }
        char name[MAX_NAME];
        int len = (int)(close - c - 1);
        if (len >= MAX_NAME) len = MAX_NAME - 1;
        snprintf(name, sizeof name, "%.*s", len, c + 1);
        if (scene_find_var(s, name) < 0) unknown_var(s, path, name, e);
        c = close;
    }
}

static void parse_text(const cJSON *obj, const char *path, const Scene *s, Entity *ent,
                       JsonErrors *e) {
    const cJSON *t = sc_get_object(obj, "text", path, false,
                                   "objeto { \"value\": \"texto {variável}\", \"size\": inteiro }", e);
    if (t == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "text");
    static const char *const keys[] = {"value", "size", "color", NULL};
    jc_check_keys(t, p, keys, e);
    ent->has_text = true;
    if (jc_read_string(t, "value", p, true, "", ent->text, sizeof ent->text, e)) {
        char vp[MAX_ERROR_TEXT];
        jc_child_path(vp, sizeof vp, p, "value");
        check_text_template(ent->text, vp, s, e);
    }
    sc_read_int(t, "size", p, false, 20, 1, 500, &ent->text_size, e);
    sc_read_color(t, "color", p, (SceneColor){255, 255, 255, 255}, &ent->text_color, e);
}

static void parse_collider(const cJSON *obj, const char *path, Entity *ent, JsonErrors *e) {
    const cJSON *c = sc_get_object(obj, "collider", path, false, "objeto { \"box\": [w, h] }", e);
    if (c == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "collider");
    static const char *const keys[] = {"box", NULL};
    jc_check_keys(c, p, keys, e);
    ent->has_collider = read_size(c, "box", p, true, &ent->box_w, &ent->box_h, e);
}

static const char *const behavior_names[] = {"axis_move", "bounce_window", "wrap_window",
                                             "destroy_offscreen", NULL};

static void parse_behavior(const cJSON *item, const char *path, const Scene *s, Behavior *b,
                           JsonErrors *e) {
    const cJSON *v = NULL;
    int kind = single_key(item, path, "comportamento", behavior_names, &v, e);
    if (kind < 0) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, behavior_names[kind]);
    b->kind = (BehaviorKind)kind;
    b->up = b->down = b->left = b->right = -1;
    b->sides = SIDE_ANY;
    if (!cJSON_IsObject(v)) {
        jc_error(e, p, "wrong_type", "esperado objeto com os parâmetros (pode ser {}), veio %s",
                 jc_type_name(v));
        return;
    }
    if (b->kind == BEHAVIOR_AXIS_MOVE) {
        static const char *const keys[] = {"up", "down", "left", "right", "speed",
                                           "clamp_to_window", NULL};
        jc_check_keys(v, p, keys, e);
        int *slots[4] = {&b->up, &b->down, &b->left, &b->right};
        bool any = false;
        for (int i = 0; i < 4; i++) {
            if (cJSON_GetObjectItemCaseSensitive(v, keys[i]) == NULL) continue;
            any = true;
            *slots[i] = read_action_ref(v, keys[i], p, s, e);
        }
        if (!any) {
            jc_error(e, p, "missing_field", "axis_move precisa de pelo menos uma ação em "
                     "\"up\", \"down\", \"left\" ou \"right\"");
        }
        sc_read_float(v, "speed", p, true, 0, 0.0, 1e6, &b->speed, e);
        jc_read_bool(v, "clamp_to_window", p, false, false, &b->clamp, e);
    } else if (b->kind == BEHAVIOR_BOUNCE_WINDOW) {
        static const char *const keys[] = {"sides", NULL};
        jc_check_keys(v, p, keys, e);
        const cJSON *sides = cJSON_GetObjectItemCaseSensitive(v, "sides");
        if (sides == NULL) return;  // padrão: as 4 bordas
        char sp[MAX_ERROR_TEXT];
        jc_child_path(sp, sizeof sp, p, "sides");
        if (!cJSON_IsArray(sides) || cJSON_GetArraySize(sides) == 0) {
            jc_error(e, sp, "wrong_type", "esperado array não vazio com \"left\", \"right\", "
                     "\"top\" e/ou \"bottom\", veio %s", jc_type_name(sides));
            return;
        }
        b->sides = 0;
        int i = 0;
        const cJSON *side;
        cJSON_ArrayForEach(side, sides) {
            char ip[MAX_ERROR_TEXT];
            jc_index_path(ip, sizeof ip, sp, i++);
            unsigned bit = cJSON_IsString(side) ? side_from_name(side->valuestring, false) : 0;
            if (bit == 0) {
                jc_error(e, ip, "invalid_value", "esperado \"left\", \"right\", \"top\" ou \"bottom\"");
            } else if (b->sides & bit) {
                jc_error(e, ip, "duplicate_value", "borda repetida");
            }
            b->sides |= bit;
        }
    } else {
        static const char *const keys[] = {NULL};  // wrap_window e destroy_offscreen: {}
        jc_check_keys(v, p, keys, e);
    }
}

static void parse_behaviors(const cJSON *obj, const char *path, const Scene *s, Entity *ent,
                            JsonErrors *e) {
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(obj, "behaviors");
    if (list == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "behaviors");
    if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) > MAX_BEHAVIORS) {
        jc_error(e, p, "wrong_type", "esperado array com até %d comportamentos, ex.: "
                 "[{\"wrap_window\": {}}], veio %s", MAX_BEHAVIORS,
                 cJSON_IsArray(list) ? "array grande demais" : jc_type_name(list));
        return;
    }
    ent->behavior_count = 0;  // sobrescreve a lista do prefab inteira
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, p, i++);
        Behavior *b = &ent->behaviors[ent->behavior_count];
        memset(b, 0, sizeof *b);
        b->kind = (BehaviorKind)-1;
        parse_behavior(item, ip, s, b, e);
        if ((int)b->kind < 0) continue;
        for (int j = 0; j < ent->behavior_count; j++) {
            if (ent->behaviors[j].kind == b->kind) {
                jc_error(e, ip, "duplicate_value", "comportamento \"%s\" repetido na mesma entidade",
                         behavior_names[b->kind]);
            }
        }
        ent->behavior_count++;
    }
}

// Lê os componentes presentes em `obj` por cima do que já está em `ent`
// (valores padrão ou os do prefab). Cada componente substitui o anterior
// inteiro: não há mistura campo a campo dentro de "shape", "text" etc.
static void parse_components(const cJSON *obj, const char *path, Scene *s, Entity *ent,
                             JsonErrors *e) {
    sc_read_pair(obj, "velocity", path, false, "[vx, vy]", &ent->vx, &ent->vy, e);
    sc_read_int(obj, "layer", path, false, ent->layer, -1000, 1000, &ent->layer, e);
    parse_tags(obj, path, s, ent, e);
    parse_shape(obj, path, ent, e);
    parse_sprite(obj, path, s, ent, e);
    parse_text(obj, path, s, ent, e);
    parse_collider(obj, path, ent, e);
    parse_behaviors(obj, path, s, ent, e);
}

// Valores padrão de uma entidade nova (sem prefab).
static void entity_defaults(Entity *ent) {
    memset(ent, 0, sizeof *ent);
    ent->scale = 1;
    ent->tint = (SceneColor){255, 255, 255, 255};
    ent->shape_color = (SceneColor){255, 255, 255, 255};
    ent->text_size = 20;
    ent->text_color = (SceneColor){255, 255, 255, 255};
}

#define COMPONENT_KEYS "velocity", "layer", "tags", "shape", "sprite", "text", "collider", "behaviors"

static void parse_prefabs(const cJSON *root, Scene *s, JsonErrors *e) {
    const char *path = "$.prefabs";
    const cJSON *prefabs = sc_get_object(root, "prefabs", "$", false,
                                         "objeto { \"nome\": { componentes } }", e);
    if (prefabs == NULL) return;
    jc_check_duplicates(prefabs, path, e);
    const cJSON *item;
    cJSON_ArrayForEach(item, prefabs) {
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, item->string);
        if (!check_name(item->string, p, "prefab", e)) continue;
        if (s->prefab_count >= MAX_PREFABS) {
            jc_error(e, p, "too_many", "prefabs demais (máximo %d)", MAX_PREFABS);
            return;
        }
        if (!cJSON_IsObject(item)) {
            jc_error(e, p, "wrong_type", "esperado objeto com componentes, veio %s",
                     jc_type_name(item));
            continue;
        }
        static const char *const keys[] = {COMPONENT_KEYS, NULL};
        jc_check_keys(item, p, keys, e);
        PrefabDef *def = &s->prefabs[s->prefab_count++];
        snprintf(def->name, sizeof def->name, "%s", item->string);
        entity_defaults(&def->entity);
        snprintf(def->entity.prefab, MAX_NAME, "%s", item->string);
        parse_components(item, p, s, &def->entity, e);
    }
}

static void parse_entities(const cJSON *root, Scene *s, JsonErrors *e) {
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
        jc_index_path(p, sizeof p, path, i++);
        if (s->entity_count >= MAX_SCENE_ENTITIES) {
            jc_error(e, p, "too_many", "entidades demais (máximo %d)", MAX_SCENE_ENTITIES);
            return;
        }
        if (!cJSON_IsObject(item)) {
            jc_error(e, p, "wrong_type", "esperado objeto, veio %s", jc_type_name(item));
            continue;
        }
        static const char *const keys[] = {"id", "prefab", "position", COMPONENT_KEYS, NULL};
        jc_check_keys(item, p, keys, e);

        Entity *ent = &s->entities[s->entity_count];
        entity_defaults(ent);
        // Prefab primeiro: os outros campos da entidade sobrescrevem os dele.
        if (cJSON_GetObjectItemCaseSensitive(item, "prefab") != NULL) {
            char name[MAX_NAME];
            if (read_name(item, "prefab", p, name, e)) {
                int pf = find_prefab(s, name);
                char pp[MAX_ERROR_TEXT];
                jc_child_path(pp, sizeof pp, p, "prefab");
                if (pf < 0) unknown_prefab(s, pp, name, e);
                else *ent = s->prefabs[pf].entity;
            }
        }

        char ip[MAX_ERROR_TEXT];
        jc_child_path(ip, sizeof ip, p, "id");
        if (read_name(item, "id", p, ent->id, e) && check_name(ent->id, ip, "id", e)) {
            int dup = find_entity(s, ent->id);
            if (dup >= 0) {
                jc_error(e, ip, "duplicate_id", "id \"%s\" repetido (já usado em $.entities[%d])",
                         ent->id, dup);
            }
        }
        sc_read_pair(item, "position", p, true, "[x, y]", &ent->x, &ent->y, e);
        parse_components(item, p, s, ent, e);
        s->entity_count++;
    }
}

// ---------------------------------------------------------------------------
// Regras
// ---------------------------------------------------------------------------

static const char *const event_names[] = {"collision", "exits_window", "action_pressed",
                                          "every_ticks", "start", NULL};

static int read_tag_ref(const cJSON *v, const char *path, const Scene *s, JsonErrors *e) {
    if (!cJSON_IsString(v)) {
        jc_error(e, path, "wrong_type", "esperado nome de tag, veio %s", jc_type_name(v));
        return -1;
    }
    int t = find_tag(s, v->valuestring);
    if (t < 0) unknown_tag(s, path, v->valuestring, e);
    return t;
}

// true se alguma entidade ou prefab com a tag `tag` tem caixa de colisão.
static bool tag_has_collider(const Scene *s, int tag) {
    for (int i = 0; i < s->entity_count; i++) {
        const Entity *e = &s->entities[i];
        if (((e->tags >> tag) & 1u) && e->has_collider) return true;
    }
    for (int i = 0; i < s->prefab_count; i++) {
        const Entity *e = &s->prefabs[i].entity;
        if (((e->tags >> tag) & 1u) && e->has_collider) return true;
    }
    return false;
}

// "when": { "collision": ["a", "b"] } etc. Devolve false se inválido.
static bool parse_event(const cJSON *rule, const char *path, const Scene *s, RuleEvent *ev,
                        JsonErrors *e) {
    const cJSON *w = sc_get_object(rule, "when", path, true,
                                   "objeto de evento, ex.: { \"collision\": [\"tagA\", \"tagB\"] }", e);
    if (w == NULL) return false;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "when");
    static const char *const keys[] = {"collision", "exits_window", "side", "action_pressed",
                                       "every_ticks", "start", NULL};
    jc_check_keys(w, p, keys, e);

    int kind = -1, found = 0;
    for (int i = 0; event_names[i]; i++) {
        if (cJSON_GetObjectItemCaseSensitive(w, event_names[i]) != NULL) { kind = i; found++; }
    }
    if (found != 1) {
        char list[MAX_ERROR_TEXT];
        jc_join(list, sizeof list, event_names, 5);
        jc_error(e, p, found ? "invalid_value" : "missing_field",
                 "use exatamente um evento: %s", list);
        return false;
    }
    ev->kind = (EventKind)kind;
    char kp[MAX_ERROR_TEXT];
    jc_child_path(kp, sizeof kp, p, event_names[kind]);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(w, event_names[kind]);
    const cJSON *side = cJSON_GetObjectItemCaseSensitive(w, "side");
    if (side != NULL && ev->kind != EVENT_EXITS_WINDOW) {
        char sp[MAX_ERROR_TEXT];
        jc_child_path(sp, sizeof sp, p, "side");
        jc_error(e, sp, "wrong_context", "\"side\" só existe junto com \"exits_window\"");
    }

    switch (ev->kind) {
    case EVENT_COLLISION:
        if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 2) {
            jc_error(e, kp, "wrong_type", "esperado [\"tagA\", \"tagB\"], veio %s",
                     cJSON_IsArray(v) ? "array com outro número de itens" : jc_type_name(v));
            return false;
        }
        for (int i = 0; i < 2; i++) {
            char ip[MAX_ERROR_TEXT];
            jc_index_path(ip, sizeof ip, kp, i);
            int t = read_tag_ref(cJSON_GetArrayItem(v, i), ip, s, e);
            if (i == 0) ev->tag_a = t; else ev->tag_b = t;
            // Sem "collider" a colisão nunca aconteceria, em silêncio.
            if (t >= 0 && !tag_has_collider(s, t)) {
                jc_error(e, ip, "missing_collider", "nenhuma entidade ou prefab com a tag \"%s\" "
                         "tem \"collider\"; sem ele esta colisão nunca acontece", s->tags[t]);
            }
        }
        return ev->tag_a >= 0 && ev->tag_b >= 0;
    case EVENT_EXITS_WINDOW:
        ev->tag = read_tag_ref(v, kp, s, e);
        ev->sides = SIDE_ANY;
        if (side != NULL) {
            char sp[MAX_ERROR_TEXT];
            jc_child_path(sp, sizeof sp, p, "side");
            ev->sides = cJSON_IsString(side) ? side_from_name(side->valuestring, true) : 0;
            if (ev->sides == 0) {
                jc_error(e, sp, "invalid_value",
                         "esperado \"left\", \"right\", \"top\", \"bottom\" ou \"any\"");
                return false;
            }
        }
        return ev->tag >= 0;
    case EVENT_ACTION_PRESSED:
        ev->action = read_action_ref(w, "action_pressed", p, s, e);
        return ev->action >= 0;
    case EVENT_EVERY_TICKS:
        sc_read_int(w, "every_ticks", p, true, 1, 1, 1000000, &ev->every, e);
        return true;
    case EVENT_START:
        if (!cJSON_IsTrue(v)) {
            jc_error(e, kp, "invalid_value", "esperado true");
            return false;
        }
        return true;
    }
    return false;
}

static const char *const op_names[] = {"eq", "ne", "lt", "lte", "gt", "gte", NULL};

static void parse_condition(const cJSON *item, const char *path, const Scene *s, Condition *c,
                            JsonErrors *e) {
    if (!cJSON_IsObject(item)) {
        jc_error(e, path, "wrong_type", "esperado objeto, ex.: {\"var\": \"pontos\", \"gte\": 5}, "
                 "veio %s", jc_type_name(item));
        return;
    }
    static const char *const keys[] = {"var", "eq", "ne", "lt", "lte", "gt", "gte", NULL};
    jc_check_keys(item, path, keys, e);
    c->var = read_var_ref(item, "var", path, s, e);
    int found = 0;
    for (int i = 0; op_names[i]; i++) {
        if (cJSON_GetObjectItemCaseSensitive(item, op_names[i]) == NULL) continue;
        found++;
        c->op = (CompareOp)i;
        jc_read_number(item, op_names[i], path, true, 0, -VAR_LIMIT, VAR_LIMIT, &c->value, e);
    }
    if (found != 1) {
        jc_error(e, path, found ? "invalid_value" : "missing_field",
                 "use exatamente um operador: eq, ne, lt, lte, gt, gte");
    }
}

// Alvo de uma ação: "a"/"b" (colisão), "self" (exits_window) ou um id da cena.
static void parse_target_value(const cJSON *v, const char *path, const Scene *s, EventKind ev,
                               Target *t, JsonErrors *e) {
    if (!cJSON_IsString(v)) {
        jc_error(e, path, "wrong_type", "esperado texto (\"a\", \"b\", \"self\" ou id), veio %s",
                 jc_type_name(v));
        return;
    }
    const char *name = v->valuestring;
    snprintf(t->id, sizeof t->id, "%s", name);
    if (strcmp(name, "a") == 0 || strcmp(name, "b") == 0) {
        t->kind = name[0] == 'a' ? TARGET_A : TARGET_B;
        if (ev != EVENT_COLLISION && (int)ev >= 0) {
            jc_error(e, path, "wrong_context", "\"%s\" só existe em regras com evento "
                     "\"collision\" (é uma das entidades que colidiram)", name);
        }
        return;
    }
    if (strcmp(name, "self") == 0) {
        t->kind = TARGET_SELF;
        if (ev != EVENT_EXITS_WINDOW && (int)ev >= 0) {
            jc_error(e, path, "wrong_context", "\"self\" só existe em regras com evento "
                     "\"exits_window\" (é a entidade que saiu)");
        }
        return;
    }
    t->kind = TARGET_ID;
    if (find_entity(s, name) >= 0) return;
    int n = 0;
    if (ev == EVENT_COLLISION) { names_buf[n++] = "a"; names_buf[n++] = "b"; }
    if (ev == EVENT_EXITS_WINDOW) names_buf[n++] = "self";
    for (int i = 0; i < s->entity_count; i++) names_buf[n++] = s->entities[i].id;
    jc_unknown_reference(e, path, "alvo", name, "\"a\"/\"b\" em collision, \"self\" em "
                         "exits_window, ou id de $.entities", names_buf, n);
}

static void parse_target(const cJSON *obj, const char *key, const char *path, const Scene *s,
                         EventKind ev, Target *t, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) {
        jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado alvo (\"a\", \"b\", "
                 "\"self\" ou id)");
        return;
    }
    parse_target_value(v, p, s, ev, t, e);
}

static const char *const do_names[] = {"add_var", "set_var", "destroy", "spawn", "set_position",
                                       "set_velocity", "reflect", "random_velocity", "restart",
                                       NULL};

static void parse_spawn(const cJSON *v, const char *p, const Scene *s, EventKind ev,
                        RuleAction *a, JsonErrors *e) {
    static const char *const keys[] = {"prefab", "at", "position", "offset", "random_offset",
                                       "velocity", NULL};
    jc_check_keys(v, p, keys, e);
    char name[MAX_NAME];
    if (read_name(v, "prefab", p, name, e)) {
        a->prefab = find_prefab(s, name);
        if (a->prefab < 0) {
            char pp[MAX_ERROR_TEXT];
            jc_child_path(pp, sizeof pp, p, "prefab");
            unknown_prefab(s, pp, name, e);
        }
    }
    bool has_at = cJSON_GetObjectItemCaseSensitive(v, "at") != NULL;
    bool has_pos = cJSON_GetObjectItemCaseSensitive(v, "position") != NULL;
    if (has_at == has_pos) {
        jc_error(e, p, has_at ? "invalid_value" : "missing_field",
                 "use exatamente um de \"at\" (alvo) ou \"position\": [x, y]");
    }
    a->has_at = has_at;
    if (has_at) parse_target(v, "at", p, s, ev, &a->target, e);
    if (has_pos) sc_read_pair(v, "position", p, true, "[x, y]", &a->x, &a->y, e);
    sc_read_pair(v, "offset", p, false, "[dx, dy]", &a->offset_x, &a->offset_y, e);
    a->has_velocity = cJSON_GetObjectItemCaseSensitive(v, "velocity") != NULL;
    sc_read_pair(v, "velocity", p, false, "[vx, vy]", &a->vx, &a->vy, e);
    const cJSON *ro = sc_get_object(v, "random_offset", p, false,
                                    "objeto { \"x\": [min, max], \"y\": [min, max] }", e);
    if (ro != NULL) {
        char rp[MAX_ERROR_TEXT];
        jc_child_path(rp, sizeof rp, p, "random_offset");
        static const char *const rkeys[] = {"x", "y", NULL};
        jc_check_keys(ro, rp, rkeys, e);
        a->has_random = true;
        read_range(ro, "x", rp, true, a->range_x, e);
        read_range(ro, "y", rp, true, a->range_y, e);
    }
}

static void parse_rule_action(const cJSON *item, const char *path, const Scene *s, EventKind ev,
                              RuleAction *a, JsonErrors *e) {
    const cJSON *v = NULL;
    int kind = single_key(item, path, "ação", do_names, &v, e);
    if (kind < 0) return;
    a->kind = (DoKind)kind;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, do_names[kind]);

    // Ações cujo valor não é objeto.
    if (a->kind == DO_DESTROY) {
        parse_target_value(v, p, s, ev, &a->target, e);
        return;
    }
    if (a->kind == DO_RESTART) {
        if (!cJSON_IsTrue(v)) jc_error(e, p, "invalid_value", "esperado true");
        return;
    }
    if (!cJSON_IsObject(v)) {
        jc_error(e, p, "wrong_type", "esperado objeto com os parâmetros de \"%s\", veio %s",
                 do_names[kind], jc_type_name(v));
        return;
    }
    switch (a->kind) {
    case DO_ADD_VAR:
    case DO_SET_VAR: {
        static const char *const keys[] = {"var", "value", NULL};
        jc_check_keys(v, p, keys, e);
        a->var = read_var_ref(v, "var", p, s, e);
        jc_read_number(v, "value", p, true, 0, -VAR_LIMIT, VAR_LIMIT, &a->value, e);
        break;
    }
    case DO_SPAWN:
        parse_spawn(v, p, s, ev, a, e);
        break;
    case DO_SET_POSITION: {
        static const char *const keys[] = {"target", "position", NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ev, &a->target, e);
        sc_read_pair(v, "position", p, true, "[x, y]", &a->x, &a->y, e);
        break;
    }
    case DO_SET_VELOCITY: {
        static const char *const keys[] = {"target", "velocity", NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ev, &a->target, e);
        sc_read_pair(v, "velocity", p, true, "[vx, vy]", &a->x, &a->y, e);
        break;
    }
    case DO_REFLECT: {
        static const char *const keys[] = {"target", "axis", NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ev, &a->target, e);
        char axis[8];
        if (jc_read_string(v, "axis", p, true, "", axis, sizeof axis, e)) {
            if (strcmp(axis, "x") == 0) a->axis = 0;
            else if (strcmp(axis, "y") == 0) a->axis = 1;
            else {
                char ap[MAX_ERROR_TEXT];
                jc_child_path(ap, sizeof ap, p, "axis");
                jc_error(e, ap, "invalid_value", "esperado \"x\" ou \"y\"");
            }
        }
        break;
    }
    case DO_RANDOM_VELOCITY: {
        static const char *const keys[] = {"target", "x", "y", NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ev, &a->target, e);
        read_range(v, "x", p, true, a->range_x, e);
        read_range(v, "y", p, true, a->range_y, e);
        break;
    }
    default:
        break;
    }
}

static void parse_rule(const cJSON *item, const char *path, const Scene *s, Rule *r,
                       JsonErrors *e) {
    if (!cJSON_IsObject(item)) {
        jc_error(e, path, "wrong_type", "esperado objeto { \"when\", \"if\", \"do\" }, veio %s",
                 jc_type_name(item));
        return;
    }
    static const char *const keys[] = {"when", "if", "do", NULL};
    jc_check_keys(item, path, keys, e);
    // Mesmo com evento inválido, as ações são conferidas (com um evento
    // "neutro"), para mostrar todos os erros de uma vez.
    // Evento inválido: o contexto fica "desconhecido" (-1) e "a"/"b"/"self"
    // não são acusados, para não gerar erros que são só consequência.
    if (!parse_event(item, path, s, &r->when, e)) r->when.kind = (EventKind)-1;

    char p[MAX_ERROR_TEXT];
    const cJSON *conds = cJSON_GetObjectItemCaseSensitive(item, "if");
    jc_child_path(p, sizeof p, path, "if");
    if (conds != NULL) {
        if (!cJSON_IsArray(conds) || cJSON_GetArraySize(conds) > MAX_CONDITIONS) {
            jc_error(e, p, "wrong_type", "esperado array com até %d condições, veio %s",
                     MAX_CONDITIONS, cJSON_IsArray(conds) ? "array grande demais" : jc_type_name(conds));
        } else {
            const cJSON *c;
            cJSON_ArrayForEach(c, conds) {
                char cp[MAX_ERROR_TEXT];
                jc_index_path(cp, sizeof cp, p, r->condition_count);
                parse_condition(c, cp, s, &r->conditions[r->condition_count++], e);
            }
        }
    }

    const cJSON *acts = cJSON_GetObjectItemCaseSensitive(item, "do");
    jc_child_path(p, sizeof p, path, "do");
    if (acts == NULL) {
        jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado array de ações");
    } else if (!cJSON_IsArray(acts) || cJSON_GetArraySize(acts) < 1 ||
               cJSON_GetArraySize(acts) > MAX_RULE_ACTIONS) {
        jc_error(e, p, "wrong_type", "esperado array com 1 a %d ações, veio %s", MAX_RULE_ACTIONS,
                 cJSON_IsArray(acts) ? "array com outro número de itens" : jc_type_name(acts));
    } else {
        const cJSON *a;
        cJSON_ArrayForEach(a, acts) {
            char ap[MAX_ERROR_TEXT];
            jc_index_path(ap, sizeof ap, p, r->action_count);
            RuleAction *ra = &r->actions[r->action_count++];
            memset(ra, 0, sizeof *ra);
            ra->kind = DO_RESTART;
            ra->var = ra->prefab = -1;
            parse_rule_action(a, ap, s, r->when.kind, ra, e);
        }
    }
}

static void parse_rules(const cJSON *root, Scene *s, JsonErrors *e) {
    const char *path = "$.rules";
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "rules");
    if (list == NULL) return;
    if (!cJSON_IsArray(list)) {
        jc_error(e, path, "wrong_type", "esperado array de regras, veio %s", jc_type_name(list));
        return;
    }
    if (cJSON_GetArraySize(list) > MAX_RULES) {
        jc_error(e, path, "too_many", "regras demais (máximo %d)", MAX_RULES);
        return;
    }
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char p[MAX_ERROR_TEXT];
        jc_index_path(p, sizeof p, path, s->rule_count);
        Rule *r = &s->rules[s->rule_count++];
        memset(r, 0, sizeof *r);
        parse_rule(item, p, s, r, e);
    }
}

// ---------------------------------------------------------------------------

void sc_parse_v2(const cJSON *root, Scene *s, JsonErrors *e) {
    long long seed;
    jc_read_int_range(root, "seed", "$", false, 0, 0, 9007199254740991LL, &seed, e);  // até 2^53-1
    s->seed = (uint64_t)seed;
    parse_actions(root, s, e);
    parse_vars(root, s, e);
    parse_prefabs(root, s, e);
    parse_entities(root, s, e);
    parse_rules(root, s, e);
}

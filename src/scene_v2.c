// scene_v2.c — partes da cena que só existem na versão 2: seed, actions,
// vars, prefabs, entidades com componentes, comportamentos e regras.
//
// Ordem de leitura (cada parte só se refere às anteriores):
//   actions, vars, states -> prefabs -> entities -> rules
// As tags não têm lista própria: uma tag passa a existir quando alguma
// entidade ou prefab a usa. As regras só podem citar tags que existem.
//
// Toda referência por nome (ação, variável, tag, prefab, id, tecla) é
// conferida aqui, antes de o jogo rodar. Nome errado vira unknown_reference
// com a sugestão mais parecida ("você quis dizer ...?").
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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
                      const char *const *names, const JcHint *hints, const cJSON **value,
                      JsonErrors *e) {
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
    jc_check_keys_hint(obj, path, names, hints, e);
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

static int find_state(const Scene *s, const char *name) {
    for (int i = 0; i < s->state_count; i++) {
        if (strcmp(s->states[i], name) == 0) return i;
    }
    return -1;
}

static int find_timer(const Scene *s, const char *name) {
    for (int i = 0; i < s->timer_count; i++) {
        if (strcmp(s->timers[i], name) == 0) return i;
    }
    return -1;
}

// Timers não têm lista própria: um nome passa a existir quando aparece em
// "timers" de uma entidade/prefab ou numa ação start_timer.
static int add_timer(Scene *s, const char *name, const char *path, JsonErrors *e) {
    int t = find_timer(s, name);
    if (t >= 0) return t;
    if (s->timer_count >= MAX_TIMERS) {
        jc_error(e, path, "too_many", "nomes de timer diferentes demais na cena (máximo %d)", MAX_TIMERS);
        return -1;
    }
    snprintf(s->timers[s->timer_count], MAX_NAME, "%s", name);
    return s->timer_count++;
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
    // "jogador.y": tentativa de ler uma entidade como se fosse variável.
    const char *dot = strchr(name, '.');
    if (dot != NULL && dot != name && dot[1] != '\0') {
        jc_error(e, path, "unknown_reference", "variável \"%s\" não existe: não há \"entidade.campo\"; "
                 "para ler uma entidade use {\"prop\": \"%s\", \"of\": \"%.*s\"} (em \"if\": "
                 "{\"prop\": \"%s\", \"of\": \"%.*s\", \"gt\": 400})", name, dot + 1, (int)(dot - name),
                 name, dot + 1, (int)(dot - name), name);
        return;
    }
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

static void unknown_state(const Scene *s, const char *path, const char *name, JsonErrors *e) {
    for (int i = 0; i < s->state_count; i++) names_buf[i] = s->states[i];
    jc_unknown_reference(e, path, "estado", name, "declare em $.states", names_buf, s->state_count);
}

static void unknown_timer(const Scene *s, const char *path, const char *name, JsonErrors *e) {
    for (int i = 0; i < s->timer_count; i++) names_buf[i] = s->timers[i];
    jc_unknown_reference(e, path, "timer", name, "inicie com a ação start_timer ou declare em "
                         "\"timers\" de uma entidade/prefab", names_buf, s->timer_count);
}

// Nome de estado (texto em `v`) -> índice, ou -1 com erro.
static int read_state_value(const cJSON *v, const char *path, const Scene *s, JsonErrors *e) {
    if (!cJSON_IsString(v)) {
        jc_error(e, path, "wrong_type", "esperado nome de estado (texto), veio %s", jc_type_name(v));
        return -1;
    }
    int st = find_state(s, v->valuestring);
    if (st < 0) unknown_state(s, path, v->valuestring, e);
    return st;
}

// Lista de estados ("active_in", "frozen_in"): ["menu", "jogo"] -> bits
// dos estados. Ausente = 0.
static uint32_t read_state_list(const cJSON *obj, const char *key, const char *path,
                                const Scene *s, JsonErrors *e) {
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (list == NULL) return 0;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) == 0) {
        jc_error(e, p, "wrong_type", "esperado array não vazio de estados, ex.: [\"jogo\"], veio %s",
                 cJSON_IsArray(list) ? "array vazio" : jc_type_name(list));
        return 0;
    }
    uint32_t mask = 0;
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, p, i++);
        int st = read_state_value(item, ip, s, e);
        if (st < 0) continue;
        if (mask & (1u << st)) jc_error(e, ip, "duplicate_value", "estado \"%s\" repetido", s->states[st]);
        mask |= 1u << st;
    }
    return mask;
}

// "active_in": estados em que vale. Ausente = 0 (todos).
static uint32_t read_active_in(const cJSON *obj, const char *path, const Scene *s, JsonErrors *e) {
    return read_state_list(obj, "active_in", path, s, e);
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

// "states": ["menu", "jogo", "fim"]. O primeiro é o estado inicial.
static void parse_states(const cJSON *root, Scene *s, JsonErrors *e) {
    const char *path = "$.states";
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "states");
    if (list == NULL) return;
    if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) < 1 || cJSON_GetArraySize(list) > MAX_STATES) {
        jc_error(e, path, "wrong_type", "esperado array com 1 a %d nomes de estado, ex.: "
                 "[\"menu\", \"jogo\", \"fim\"] (o primeiro é o inicial), veio %s", MAX_STATES,
                 cJSON_IsArray(list) ? "array com outro número de itens" : jc_type_name(list));
        return;
    }
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char p[MAX_ERROR_TEXT];
        jc_index_path(p, sizeof p, path, i++);
        if (!cJSON_IsString(item)) {
            jc_error(e, p, "wrong_type", "esperado nome de estado (texto), veio %s", jc_type_name(item));
            continue;
        }
        if (!check_name(item->valuestring, p, "estado", e)) continue;
        if (find_state(s, item->valuestring) >= 0) {
            jc_error(e, p, "duplicate_value", "estado \"%s\" repetido", item->valuestring);
            continue;
        }
        snprintf(s->states[s->state_count++], MAX_NAME, "%s", item->valuestring);
    }
}

// ---------------------------------------------------------------------------
// Componentes de entidade/prefab
// ---------------------------------------------------------------------------

// Campos inventados comuns em entidades e prefabs, com o recurso certo.
static const JcHint entity_hints[] = {
    {"follow", "para ficar presa a outra entidade use \"attach_to\": \"id\" (com \"attach_offset\"); "
               "para uma cauda que segue a cabeça, spawn \"at\" com \"lifetime\" (ver scenes/snake.json)"},
    {"parent", "use \"attach_to\": \"id\" e \"attach_offset\": [dx, dy]"},
    {"attach", "use \"attach_to\": \"id\" e \"attach_offset\": [dx, dy]"},
    {"offset", "use \"attach_offset\": [dx, dy] junto com \"attach_to\""},
    {"angle", "use \"rotation\": graus (sentido horário; 0 = frente para cima)"},
    {"hud", "use \"screen_space\": true (posição na tela, não segue a câmera)"},
    {"fixed", "use \"screen_space\": true (posição na tela, não segue a câmera)"},
    {"frozen", "use \"frozen_in\": [estados]"}, {"paused", "use \"frozen_in\": [estados]"},
    {"physics", "use \"body\": {\"gravity\": 900} e \"collider\": {\"box\": [w, h], \"solid\": true}"},
    {"solid", "\"solid\" fica dentro de \"collider\": {\"box\": [w, h], \"solid\": true}"},
    {"timer", "use \"timers\": {\"nome\": passos} e o evento {\"timer\": \"nome\"}"},
    {"ttl", "use \"lifetime\": passos até ser destruída"},
    {"life", "use \"lifetime\": passos até ser destruída"},
    {"duration", "use \"lifetime\": passos até ser destruída"},
    {"hidden", "use \"visible\": false, as ações hide/show ou \"active_in\""},
    {"hide", "use \"visible\": false, as ações hide/show ou \"active_in\""},
    {"show", "use \"visible\", as ações hide/show ou \"active_in\""},
    {"state", "use \"active_in\": [estados de $.states]"},
    {"states", "use \"active_in\": [estados de $.states]"},
    {"speed", "a velocidade é \"velocity\": [vx, vy]; para teclas, o comportamento axis_move tem \"speed\""},
    {"gravity", "a gravidade fica em \"body\": {\"gravity\": 900}"},
    {"color", "a cor fica dentro de \"shape\" ou \"text\""},
    {"repeat", "use \"grid\": {\"cols\": n, \"rows\": n, \"spacing\": [dx, dy]}"},
    {"copies", "use \"grid\": {\"cols\": n, \"rows\": n, \"spacing\": [dx, dy]}"},
    {NULL, NULL}};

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
                                       "objeto { \"rect\": [w, h] }, { \"circle\": raio } ou "
                                       "{ \"triangle\": [w, h] }", e);
    if (shape == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "shape");
    static const char *const keys[] = {"rect", "circle", "triangle", "color", NULL};
    jc_check_keys(shape, p, keys, e);
    bool has_rect = cJSON_GetObjectItemCaseSensitive(shape, "rect") != NULL;
    bool has_circle = cJSON_GetObjectItemCaseSensitive(shape, "circle") != NULL;
    bool has_tri = cJSON_GetObjectItemCaseSensitive(shape, "triangle") != NULL;
    if (has_rect + has_circle + has_tri != 1) {
        jc_error(e, p, (has_rect + has_circle + has_tri) ? "invalid_value" : "missing_field",
                 "use exatamente um de \"rect\": [w, h], \"circle\": raio ou \"triangle\": [w, h]");
        return;
    }
    ent->shape_color = (SceneColor){255, 255, 255, 255};
    if (has_rect) {
        ent->shape = SHAPE_RECT;
        read_size(shape, "rect", p, true, &ent->shape_w, &ent->shape_h, e);
    } else if (has_tri) {
        // Ponta para a "frente" da entidade (para cima com rotação 0).
        ent->shape = SHAPE_TRIANGLE;
        read_size(shape, "triangle", p, true, &ent->shape_w, &ent->shape_h, e);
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
    sc_read_float(sp, "rotation", p, false, 0.0f, -360000.0, 360000.0, &ent->sprite_rotation, e);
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
    const cJSON *c = sc_get_object(obj, "collider", path, false,
                                   "objeto { \"box\": [w, h], \"solid\": false }", e);
    if (c == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "collider");
    static const char *const keys[] = {"box", "solid", NULL};
    jc_check_keys(c, p, keys, e);
    ent->has_collider = read_size(c, "box", p, true, &ent->box_w, &ent->box_h, e);
    jc_read_bool(c, "solid", p, false, false, &ent->solid, e);
}

// "body": {"gravity": 900} — física de plataforma: a gravidade soma em vy
// a cada passo e a entidade não atravessa colliders "solid" (ver world.c).
static void parse_body(const cJSON *obj, const char *path, Entity *ent, JsonErrors *e) {
    const cJSON *b = sc_get_object(obj, "body", path, false, "objeto { \"gravity\": px/s² }", e);
    if (b == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "body");
    static const char *const keys[] = {"gravity", NULL};
    jc_check_keys(b, p, keys, e);
    ent->has_body = true;
    sc_read_float(b, "gravity", p, false, 0, -1e6, 1e6, &ent->gravity, e);
}

// "attach_to": "id" e "attach_offset": [dx, dy] — a entidade fica presa a
// outra (posição dela + offset). O id é conferido depois das entidades
// (check_attachments), porque pode vir mais abaixo na lista.
static void parse_attach(const cJSON *obj, const char *path, Entity *ent, JsonErrors *e) {
    if (cJSON_GetObjectItemCaseSensitive(obj, "attach_to") != NULL) {
        ent->has_attach = read_name(obj, "attach_to", path, ent->attach, e);
        ent->attach_dx = ent->attach_dy = 0;
    }
    if (cJSON_GetObjectItemCaseSensitive(obj, "attach_offset") != NULL) {
        sc_read_pair(obj, "attach_offset", path, false, "[dx, dy]", &ent->attach_dx, &ent->attach_dy, e);
        if (!ent->has_attach) {
            char p[MAX_ERROR_TEXT];
            jc_child_path(p, sizeof p, path, "attach_offset");
            jc_error(e, p, "wrong_context", "\"attach_offset\" só vale junto com \"attach_to\": \"id\"");
        }
    }
}

static const char *const behavior_names[] = {"axis_move", "bounce_window", "wrap_window",
                                             "destroy_offscreen", NULL};

static void parse_behavior(const cJSON *item, const char *path, const Scene *s, Behavior *b,
                           JsonErrors *e) {
    const cJSON *v = NULL;
    int kind = single_key(item, path, "comportamento", behavior_names, NULL, &v, e);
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
    // "active_in" vale para qualquer comportamento: só funciona nesses estados.
    b->active_in = read_active_in(v, p, s, e);
    if (b->kind == BEHAVIOR_AXIS_MOVE) {
        static const char *const keys[] = {"up", "down", "left", "right", "speed",
                                           "clamp_to_window", "active_in", NULL};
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
        static const char *const keys[] = {"sides", "active_in", NULL};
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
        static const char *const keys[] = {"active_in", NULL};  // wrap_window e destroy_offscreen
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
// "timers": {"piscar": 30} — timers que começam a contar quando a entidade
// entra no jogo. Substitui a lista do prefab inteira.
static void parse_entity_timers(const cJSON *obj, const char *path, Scene *s, Entity *ent,
                                JsonErrors *e) {
    const cJSON *t = sc_get_object(obj, "timers", path, false,
                                   "objeto { \"nome\": passos }, ex.: { \"explodir\": 120 }", e);
    if (t == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "timers");
    jc_check_duplicates(t, p, e);
    ent->timer_count = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, t) {
        char ip[MAX_ERROR_TEXT];
        jc_child_path(ip, sizeof ip, p, item->string);
        if (!check_name(item->string, ip, "timer", e)) continue;
        if (ent->timer_count >= MAX_ENTITY_TIMERS) {
            jc_error(e, ip, "too_many", "timers demais na mesma entidade (máximo %d)", MAX_ENTITY_TIMERS);
            return;
        }
        int name = add_timer(s, item->string, ip, e);
        int ticks;
        sc_read_int(t, item->string, p, true, 1, 1, 10000000, &ticks, e);
        if (name < 0) continue;
        ent->timers[ent->timer_count].name = name;
        ent->timers[ent->timer_count].left = ticks;
        ent->timer_count++;
    }
}

static void parse_components(const cJSON *obj, const char *path, Scene *s, Entity *ent,
                             JsonErrors *e) {
    sc_read_pair(obj, "velocity", path, false, "[vx, vy]", &ent->vx, &ent->vy, e);
    sc_read_int(obj, "lifetime", path, false, ent->lifetime, 1, 10000000, &ent->lifetime, e);
    jc_read_bool(obj, "visible", path, false, ent->visible, &ent->visible, e);
    if (cJSON_GetObjectItemCaseSensitive(obj, "active_in") != NULL)
        ent->active_in = read_active_in(obj, path, s, e);
    parse_entity_timers(obj, path, s, ent, e);
    sc_read_int(obj, "layer", path, false, ent->layer, -1000, 1000, &ent->layer, e);
    parse_tags(obj, path, s, ent, e);
    parse_shape(obj, path, ent, e);
    parse_sprite(obj, path, s, ent, e);
    parse_text(obj, path, s, ent, e);
    parse_collider(obj, path, ent, e);
    parse_behaviors(obj, path, s, ent, e);
    sc_read_float(obj, "rotation", path, false, ent->rotation, -360000.0, 360000.0, &ent->rotation, e);
    parse_body(obj, path, ent, e);
    jc_read_bool(obj, "screen_space", path, false, ent->screen_space, &ent->screen_space, e);
    parse_attach(obj, path, ent, e);
    if (cJSON_GetObjectItemCaseSensitive(obj, "frozen_in") != NULL)
        ent->frozen_in = read_state_list(obj, "frozen_in", path, s, e);
    // Corpo sem caixa não teria com o que bater nos sólidos.
    if (ent->has_body && !ent->has_collider) {
        char bp[MAX_ERROR_TEXT];
        jc_child_path(bp, sizeof bp, path, "body");
        jc_error(e, bp, "missing_field", "\"body\" precisa de \"collider\": {\"box\": [w, h]} na "
                 "mesma entidade (é a caixa que bate nos sólidos)");
    }
}

// Valores padrão de uma entidade nova (sem prefab).
static void entity_defaults(Entity *ent) {
    memset(ent, 0, sizeof *ent);
    ent->scale = 1;
    ent->visible = true;
    ent->tint = (SceneColor){255, 255, 255, 255};
    ent->shape_color = (SceneColor){255, 255, 255, 255};
    ent->text_size = 20;
    ent->text_color = (SceneColor){255, 255, 255, 255};
}

#define COMPONENT_KEYS "velocity", "layer", "tags", "shape", "sprite", "text", "collider", \
                       "behaviors", "lifetime", "visible", "active_in", "timers", "rotation", \
                       "body", "screen_space", "attach_to", "attach_offset", "frozen_in"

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
        jc_check_keys_hint(item, p, keys, entity_hints, e);
        PrefabDef *def = &s->prefabs[s->prefab_count++];
        snprintf(def->name, sizeof def->name, "%s", item->string);
        entity_defaults(&def->entity);
        snprintf(def->entity.prefab, MAX_NAME, "%s", item->string);
        parse_components(item, p, s, &def->entity, e);
    }
}

// "grid": {"cols": 10, "rows": 4, "spacing": [80, 28]} repete a entidade
// numa grade. Devolve false (com erro) se inválido.
static bool parse_grid(const cJSON *obj, const char *path, int *cols, int *rows, float *dx,
                       float *dy, JsonErrors *e) {
    const cJSON *g = sc_get_object(obj, "grid", path, false,
                                   "objeto { \"cols\": n, \"rows\": n, \"spacing\": [dx, dy] }", e);
    if (g == NULL) return false;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "grid");
    static const char *const keys[] = {"cols", "rows", "spacing", NULL};
    jc_check_keys(g, p, keys, e);
    sc_read_int(g, "cols", p, true, 1, 1, MAX_GRID, cols, e);
    sc_read_int(g, "rows", p, true, 1, 1, MAX_GRID, rows, e);
    return sc_read_pair(g, "spacing", p, true, "[dx, dy]", dx, dy, e);
}

// Confere se o id já existe; erro duplicate_id apontando para `path`.
static void check_duplicate_id(const Scene *s, const char *id, const char *path, JsonErrors *e) {
    int dup = find_entity(s, id);
    if (dup >= 0) jc_error(e, path, "duplicate_id", "id \"%s\" repetido (já existe outra entidade "
                           "com esse id)", id);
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
            jc_error(e, p, "too_many", "entidades demais (máximo %d, contando as do \"grid\")",
                     MAX_SCENE_ENTITIES);
            return;
        }
        if (!cJSON_IsObject(item)) {
            jc_error(e, p, "wrong_type", "esperado objeto, veio %s", jc_type_name(item));
            continue;
        }
        static const char *const keys[] = {"id", "prefab", "position", "grid", COMPONENT_KEYS, NULL};
        jc_check_keys_hint(item, p, keys, entity_hints, e);

        Entity ent;
        entity_defaults(&ent);
        // Prefab primeiro: os outros campos da entidade sobrescrevem os dele.
        if (cJSON_GetObjectItemCaseSensitive(item, "prefab") != NULL) {
            char name[MAX_NAME];
            if (read_name(item, "prefab", p, name, e)) {
                int pf = find_prefab(s, name);
                char pp[MAX_ERROR_TEXT];
                jc_child_path(pp, sizeof pp, p, "prefab");
                if (pf < 0) unknown_prefab(s, pp, name, e);
                else ent = s->prefabs[pf].entity;
            }
        }

        char ip[MAX_ERROR_TEXT];
        jc_child_path(ip, sizeof ip, p, "id");
        bool id_ok = read_name(item, "id", p, ent.id, e) && check_name(ent.id, ip, "id", e);
        sc_read_pair(item, "position", p, true, "[x, y]", &ent.x, &ent.y, e);
        parse_components(item, p, s, &ent, e);

        // Sem grid: uma entidade só.
        int cols = 1, rows = 1;
        float dx = 0, dy = 0;
        bool grid = cJSON_GetObjectItemCaseSensitive(item, "grid") != NULL;
        if (!grid) {
            if (id_ok) check_duplicate_id(s, ent.id, ip, e);
            s->entities[s->entity_count++] = ent;
            continue;
        }
        if (!parse_grid(item, p, &cols, &rows, &dx, &dy, e) || !id_ok) continue;
        // Grade: ids "id[coluna,linha]" (a partir de 0), posição = a do
        // canto (coluna 0, linha 0) + coluna * dx, linha * dy. A ordem de
        // criação é linha por linha, da esquerda para a direita.
        char gp[MAX_ERROR_TEXT];
        jc_child_path(gp, sizeof gp, p, "grid");
        if (s->entity_count + cols * rows > MAX_SCENE_ENTITIES) {
            jc_error(e, gp, "too_many", "a grade cria %d entidades e passa do limite de %d "
                     "entidades iniciais", cols * rows, MAX_SCENE_ENTITIES);
            return;
        }
        if (strlen(ent.id) + 12 >= MAX_NAME) {
            jc_error(e, ip, "too_long", "id longo demais para grade (com \"[coluna,linha]\" passa de "
                     "%d caracteres)", MAX_NAME - 1);
            continue;
        }
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                Entity *cell = &s->entities[s->entity_count];
                *cell = ent;
                snprintf(cell->id, sizeof cell->id, "%s[%d,%d]", ent.id, c, r);
                cell->x = ent.x + (float)c * dx;
                cell->y = ent.y + (float)r * dy;
                check_duplicate_id(s, cell->id, ip, e);
                s->entity_count++;
            }
        }
    }
}

// Confere um "attach_to" de `obj` (entidade ou prefab no JSON): o id tem
// que ser de uma entidade da cena e não pode ser a própria entidade.
static void check_attach_of(const cJSON *obj, const char *path, const Scene *s, JsonErrors *e) {
    const cJSON *to = cJSON_GetObjectItemCaseSensitive(obj, "attach_to");
    if (!cJSON_IsString(to) || to->valuestring[0] == '\0') return;  // erro de tipo já acusado
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "attach_to");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(obj, "id");
    if (cJSON_IsString(id) && strcmp(id->valuestring, to->valuestring) == 0 &&
        cJSON_GetObjectItemCaseSensitive(obj, "grid") == NULL) {
        jc_error(e, p, "invalid_value", "uma entidade não pode ficar presa a ela mesma");
        return;
    }
    if (find_entity(s, to->valuestring) >= 0) return;
    int n = 0;
    for (int i = 0; i < s->entity_count; i++) names_buf[n++] = s->entities[i].id;
    jc_unknown_reference(e, p, "entidade", to->valuestring, "use um id de $.entities", names_buf, n);
}

// Depois das entidades (o id pode estar mais abaixo na lista).
static void check_attachments(const cJSON *root, const Scene *s, JsonErrors *e) {
    const cJSON *prefabs = cJSON_GetObjectItemCaseSensitive(root, "prefabs");
    const cJSON *item;
    if (cJSON_IsObject(prefabs)) {
        cJSON_ArrayForEach(item, prefabs) {
            char p[MAX_ERROR_TEXT];
            jc_child_path(p, sizeof p, "$.prefabs", item->string);
            if (cJSON_IsObject(item)) check_attach_of(item, p, s, e);
        }
    }
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "entities");
    if (!cJSON_IsArray(list)) return;
    int i = 0;
    cJSON_ArrayForEach(item, list) {
        char p[MAX_ERROR_TEXT];
        jc_index_path(p, sizeof p, "$.entities", i++);
        if (cJSON_IsObject(item)) check_attach_of(item, p, s, e);
    }
}

// "camera": {"follow": "id", "bounds": [x_min, y_min, x_max, y_max]}.
static void parse_camera(const cJSON *root, Scene *s, JsonErrors *e) {
    const cJSON *c = sc_get_object(root, "camera", "$", false,
                                   "objeto { \"follow\": \"id\", \"bounds\": [x_min, y_min, x_max, y_max] }", e);
    if (c == NULL) return;
    const char *path = "$.camera";
    static const char *const keys[] = {"follow", "bounds", NULL};
    static const JcHint hints[] = {
        {"target", "use \"follow\": \"id\""}, {"limits", "use \"bounds\": [x_min, y_min, x_max, y_max]"},
        {"world", "use \"bounds\": [x_min, y_min, x_max, y_max]"}, {NULL, NULL}};
    jc_check_keys_hint(c, path, keys, hints, e);
    s->has_camera = true;
    if (read_name(c, "follow", path, s->camera_follow, e) && find_entity(s, s->camera_follow) < 0) {
        int n = 0;
        for (int i = 0; i < s->entity_count; i++) names_buf[n++] = s->entities[i].id;
        jc_unknown_reference(e, "$.camera.follow", "entidade", s->camera_follow,
                             "use um id de $.entities", names_buf, n);
    }
    if (cJSON_GetObjectItemCaseSensitive(c, "bounds") == NULL) return;
    double b[4] = {0, 0, 0, 0};
    if (!jc_read_numbers(c, "bounds", path, true, 4, b, NUMBER_LIMIT, b, "[x_min, y_min, x_max, y_max]", e))
        return;
    if (b[0] >= b[2] || b[1] >= b[3]) {
        jc_error(e, "$.camera.bounds", "invalid_value", "esperado x_min < x_max e y_min < y_max, "
                 "veio [%g, %g, %g, %g]", b[0], b[1], b[2], b[3]);
        return;
    }
    s->has_bounds = true;
    for (int i = 0; i < 4; i++) s->bounds[i] = (float)b[i];
}

// ---------------------------------------------------------------------------
// Regras
// ---------------------------------------------------------------------------

static const char *const event_names[] = {"collision", "exits_window", "action_pressed",
                                          "every_ticks", "start", "timer", "enters_state",
                                          "action_held", NULL};
#define EVENT_COUNT 8

// Nomes de evento que costumam ser inventados -> o evento certo.
static const JcHint event_hints[] = {
    {"key", "action_pressed"}, {"key_pressed", "action_pressed"}, {"pressed", "action_pressed"},
    {"key_down", "action_held"}, {"held", "action_held"}, {"hold", "action_held"},
    {"action_down", "action_held"}, {"while_pressed", "action_held"}, {"key_held", "action_held"},
    {"action", "action_pressed"}, {"input", "action_pressed"}, {"tick", "every_ticks"},
    {"every", "every_ticks"}, {"interval", "every_ticks"}, {"overlap", "collision"},
    {"hit", "collision"}, {"touch", "collision"}, {"collide", "collision"},
    {"offscreen", "exits_window"}, {"leaves_window", "exits_window"}, {"state", "enters_state"},
    {"on_state", "enters_state"}, {"delay", "timer"}, {"after", "timer"}, {"timeout", "timer"},
    {"init", "start"}, {"begin", "start"}, {NULL, NULL}};

// Contexto de uma regra para conferir os alvos das ações.
typedef struct {
    int event;                 // EventKind, ou -1 se não deu para saber o evento
    bool spawned;              // já houve um "spawn" antes, nesta lista "do"
} RuleContext;

// Contexto da regra que está sendo lida, para os valores {"prop", "of"}
// conferirem o alvo ("a" só em collision etc.). NULL fora de regras.
static const RuleContext *value_ctx;

static void parse_target_value(const cJSON *v, const char *path, const Scene *s,
                               const RuleContext *ctx, Target *t, JsonErrors *e);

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

// Índice do evento com esse nome (ou do evento que a dica aponta), ou -1.
static int event_index(const char *name) {
    const char *hint = jc_find_hint(event_hints, name);
    if (hint != NULL) name = hint;
    for (int i = 0; event_names[i]; i++) {
        if (strcmp(event_names[i], name) == 0) return i;
    }
    return -1;
}

// Confere as chaves de "when". Não usa jc_check_keys porque "side" não é
// um evento (é um modificador de exits_window) e não deve aparecer na lista
// de eventos. Devolve o evento que uma chave desconhecida provavelmente
// queria dizer (ex.: "colision" -> collision), ou -1.
static int check_event_keys(const cJSON *w, const char *path, JsonErrors *e) {
    jc_check_duplicates(w, path, e);
    char list[MAX_ERROR_TEXT];
    jc_join(list, sizeof list, event_names, EVENT_COUNT);
    int guess = -1;
    const cJSON *item;
    cJSON_ArrayForEach(item, w) {
        if (strcmp(item->string, "side") == 0 || strcmp(item->string, "since_state") == 0) continue;
        bool known = false;
        for (int i = 0; event_names[i]; i++) {
            if (strcmp(item->string, event_names[i]) == 0) known = true;
        }
        if (known) continue;
        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, item->string);
        const char *best = jc_find_hint(event_hints, item->string);
        if (best == NULL) best = jc_closest(item->string, event_names, EVENT_COUNT);
        if (best != NULL) {
            guess = event_index(best);
            jc_error(e, p, "unknown_field", "evento desconhecido; você quis dizer \"%s\"? Eventos: %s "
                     "(\"side\" só acompanha exits_window; \"since_state\", every_ticks)", best, list);
        } else {
            jc_error(e, p, "unknown_field", "evento desconhecido; eventos: %s (\"side\" só acompanha "
                     "exits_window; \"since_state\", every_ticks)", list);
        }
    }
    return guess;
}

// "when": { "collision": ["a", "b"] } etc. Devolve false se inválido.
// `ctx_event` recebe o evento para conferir o contexto das ações, mesmo
// quando o valor do evento tem erro (ex.: tag que não existe), ou -1.
static bool parse_event(const cJSON *rule, const char *path, Scene *s, RuleEvent *ev,
                        int *ctx_event, JsonErrors *e) {
    *ctx_event = -1;
    const cJSON *w = sc_get_object(rule, "when", path, true,
                                   "objeto de evento, ex.: { \"collision\": [\"tagA\", \"tagB\"] }", e);
    if (w == NULL) return false;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "when");
    int guess = check_event_keys(w, p, e);

    int kind = -1, found = 0;
    for (int i = 0; event_names[i]; i++) {
        if (cJSON_GetObjectItemCaseSensitive(w, event_names[i]) != NULL) { kind = i; found++; }
    }
    if (found == 0 && guess >= 0) {
        *ctx_event = guess;  // já acusado como campo desconhecido
        return false;
    }
    if (found != 1) {
        char list[MAX_ERROR_TEXT];
        jc_join(list, sizeof list, event_names, EVENT_COUNT);
        jc_error(e, p, found ? "invalid_value" : "missing_field",
                 "use exatamente um evento: %s", list);
        return false;
    }
    ev->kind = (EventKind)kind;
    *ctx_event = kind;
    char kp[MAX_ERROR_TEXT];
    jc_child_path(kp, sizeof kp, p, event_names[kind]);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(w, event_names[kind]);
    const cJSON *side = cJSON_GetObjectItemCaseSensitive(w, "side");
    if (side != NULL && ev->kind != EVENT_EXITS_WINDOW) {
        char sp[MAX_ERROR_TEXT];
        jc_child_path(sp, sizeof sp, p, "side");
        jc_error(e, sp, "wrong_context", "\"side\" só existe junto com \"exits_window\"");
    }
    if (cJSON_GetObjectItemCaseSensitive(w, "since_state") != NULL) {
        char sp[MAX_ERROR_TEXT];
        jc_child_path(sp, sizeof sp, p, "since_state");
        if (ev->kind != EVENT_EVERY_TICKS)
            jc_error(e, sp, "wrong_context", "\"since_state\" só existe junto com \"every_ticks\"");
        else
            jc_read_bool(w, "since_state", p, false, false, &ev->since_state, e);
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
    case EVENT_ACTION_HELD:
        ev->action = read_action_ref(w, "action_held", p, s, e);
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
    case EVENT_TIMER:
        if (!cJSON_IsString(v)) {
            jc_error(e, kp, "wrong_type", "esperado nome de timer (texto), veio %s", jc_type_name(v));
            return false;
        }
        ev->timer = find_timer(s, v->valuestring);
        if (ev->timer < 0) unknown_timer(s, kp, v->valuestring, e);
        return ev->timer >= 0;
    case EVENT_ENTERS_STATE:
        ev->state = read_state_value(v, kp, s, e);
        return ev->state >= 0;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Valores: número fixo ou objeto estruturado (ver Value em scene.h)
// ---------------------------------------------------------------------------

static const char *const value_kinds[] = {"var", "count", "random", "random_int", "choice", "prop", NULL};
static const char *const value_keys[] = {"var", "count", "random", "random_int", "choice", "prop",
                                         "of", "mul", "add", NULL};
#define VALUE_HINT "número ou objeto {\"var\": nome}, {\"count\": tag}, {\"random\": [min, max]}, " \
                   "{\"random_int\": [a, b]}, {\"choice\": [n1, n2, ...]} ou {\"prop\": \"x\", \"of\": alvo}, " \
                   "com \"mul\" e \"add\" opcionais"

// Propriedades que {"prop"} lê (mesma ordem de PropKind).
static const char *const prop_names[] = {"x", "y", "vx", "vy", "rotation", "on_ground", NULL};
#define PROP_COUNT 6

static const JcHint prop_hints[] = {
    {"position", "use \"x\" ou \"y\" (um número por vez)"}, {"velocity", "use \"vx\" ou \"vy\""},
    {"angle", "rotation"}, {"pos_x", "x"}, {"pos_y", "y"}, {"grounded", "on_ground"},
    {NULL, NULL}};

// Lê o nome de propriedade em `v` (texto) -> PropKind, ou -1 com erro.
static int read_prop_name(const cJSON *v, const char *path, JsonErrors *e) {
    char list[MAX_ERROR_TEXT];
    jc_join(list, sizeof list, prop_names, PROP_COUNT);
    if (!cJSON_IsString(v)) {
        jc_error(e, path, "wrong_type", "esperado nome de propriedade (%s), veio %s", list, jc_type_name(v));
        return -1;
    }
    for (int i = 0; prop_names[i]; i++) {
        if (strcmp(prop_names[i], v->valuestring) == 0) return i;
    }
    const char *hint = jc_find_hint(prop_hints, v->valuestring);
    const char *best = hint ? hint : jc_closest(v->valuestring, prop_names, PROP_COUNT);
    if (best != NULL && hint != NULL && strchr(hint, ' ') != NULL)
        jc_error(e, path, "invalid_value", "propriedade \"%s\" não existe: %s. Opções: %s",
                 v->valuestring, hint, list);
    else if (best != NULL)
        jc_error(e, path, "invalid_value", "propriedade \"%s\" não existe; você quis dizer \"%s\"? "
                 "Opções: %s", v->valuestring, best, list);
    else
        jc_error(e, path, "invalid_value", "propriedade \"%s\" não existe; opções: %s", v->valuestring, list);
    return -1;
}

// "of" de {"prop"}: alvo de uma entidade só ("a", "b", "self", "spawned"
// ou id; {"tag"} não, porque seriam várias).
static bool read_prop_of(const cJSON *obj, const char *path, const Scene *s, Target *t, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "of");
    const cJSON *of = cJSON_GetObjectItemCaseSensitive(obj, "of");
    if (of == NULL) {
        jc_error(e, p, "missing_field", "campo obrigatório ausente; diga de qual entidade: \"of\": "
                 "\"self\", \"a\", \"b\" ou um id");
        return false;
    }
    if (cJSON_IsObject(of)) {
        jc_error(e, p, "wrong_type", "{\"tag\"} são várias entidades; \"of\" precisa de uma só: "
                 "\"self\", \"a\", \"b\", \"spawned\" ou um id");
        return false;
    }
    if (value_ctx == NULL) {
        jc_error(e, p, "wrong_context", "{\"prop\"} só existe dentro de regras");
        return false;
    }
    int before = e->count;
    parse_target_value(of, p, s, value_ctx, t, e);
    return e->count == before;
}

// Texto onde vai um VALOR: explica por que não vale e mostra a forma certa.
// Ex.: "x*2" -> {"var": "x", "mul": 2}; "jogador.y" -> {"prop": "y", "of": "jogador"}.
static void string_value_error(const char *text, const char *path, const Scene *s, JsonErrors *e) {
    char name[MAX_NAME], field[MAX_NAME];
    char op = 0;
    double num = 0;
    int used = 0;
    char *end;
    double plain = strtod(text, &end);
    if (end != text && *end == '\0') {
        jc_error(e, path, "wrong_type", "número entre aspas; escreva %g sem aspas", plain);
        return;
    }
    // "nome.campo": leitura de propriedade de entidade.
    if (sscanf(text, " %63[A-Za-z0-9_] . %63[A-Za-z_] %n", name, field, &used) == 2 && text[used] == '\0') {
        jc_error(e, path, "wrong_type", "não existe \"entidade.campo\" em texto; para ler uma "
                 "propriedade use {\"prop\": \"%s\", \"of\": \"%s\"} (props: x, y, vx, vy, rotation, "
                 "on_ground)", field, name);
        return;
    }
    // "nome op número": conta simples com uma variável.
    if (sscanf(text, " %63[A-Za-z0-9_] %c %lf %n", name, &op, &num, &used) == 3 && text[used] == '\0' &&
        strchr("*+-/", op) != NULL) {
        const char *key = (op == '*' || op == '/') ? "mul" : "add";
        double k = op == '*' ? num : op == '/' ? (num != 0 ? 1 / num : 0) : op == '+' ? num : -num;
        jc_error(e, path, "wrong_type", "não existe expressão em texto (\"%s\"); use um valor "
                 "estruturado: {\"var\": \"%s\", \"%s\": %g} (resultado = var × mul + add)%s",
                 text, name, key, k, scene_find_var(s, name) < 0 ? "; e declare a variável em $.vars" : "");
        return;
    }
    if (scene_find_var(s, text) >= 0) {
        jc_error(e, path, "wrong_type", "nome de variável solto; use {\"var\": \"%s\"}", text);
        return;
    }
    jc_error(e, path, "wrong_type", "não existe expressão em texto; esperado " VALUE_HINT
             ". Ex.: \"x * 2\" vira {\"var\": \"x\", \"mul\": 2}");
}

// Faixa [a, b] de random/random_int dentro de [min, max].
static bool read_value_range(const cJSON *v, const char *key, const char *path, double min,
                             double max, bool integer, Value *out, JsonErrors *e) {
    double r[2] = {0, 0};
    double limit = fmax(fabs(min), fabs(max));
    if (!jc_read_numbers(v, key, path, true, 2, r, limit, r, "[mínimo, máximo]", e)) return false;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    if (r[0] < min || r[1] > max) {
        jc_error(e, p, "out_of_range", "faixa [%g, %g] fora do intervalo [%g, %g]", r[0], r[1], min, max);
        return false;
    }
    if (integer && (r[0] != floor(r[0]) || r[1] != floor(r[1]))) {
        jc_error(e, p, "not_integer", "random_int espera dois inteiros [a, b]");
        return false;
    }
    if (r[0] > r[1]) {
        jc_error(e, p, "invalid_value", "mínimo %g maior que máximo %g", r[0], r[1]);
        return false;
    }
    out->a = r[0];
    out->b = r[1];
    return true;
}

// Lê um valor em `v`. `min`/`max` limitam os números escritos na cena
// (número fixo, faixas e opções). O que só se sabe durante o jogo (var,
// count) é limitado por quem usa o valor (world.c).
static bool parse_value(const cJSON *v, const char *path, const Scene *s, double min, double max,
                        Value *out, JsonErrors *e) {
    memset(out, 0, sizeof *out);
    out->mul = 1;
    if (cJSON_IsNumber(v)) {
        double d = v->valuedouble;
        if (!isfinite(d) || d < min || d > max) {
            jc_error(e, path, "out_of_range", "valor %g fora do intervalo [%g, %g]", d, min, max);
            return false;
        }
        out->kind = VALUE_NUMBER;
        out->a = d;
        return true;
    }
    if (cJSON_IsString(v)) {
        string_value_error(v->valuestring, path, s, e);
        return false;
    }
    if (!cJSON_IsObject(v)) {
        jc_error(e, path, "wrong_type", "esperado " VALUE_HINT ", veio %s", jc_type_name(v));
        return false;
    }
    static const JcHint hints[] = {
        {"expr", "não há expressões em texto; use {\"var\": nome, \"mul\": n, \"add\": n}"},
        {"entity", "para ler uma entidade use {\"prop\": \"x\", \"of\": \"id\"}"},
        {"target", "para ler uma entidade use {\"prop\": \"x\", \"of\": \"id\"}"},
        {"tag", "para contar entidades use {\"count\": \"tag\"}"},
        {"min", "use {\"random\": [min, max]}"}, {"max", "use {\"random\": [min, max]}"},
        {NULL, NULL}};
    jc_check_keys_hint(v, path, value_keys, hints, e);
    int kind = -1, found = 0;
    for (int i = 0; value_kinds[i]; i++) {
        if (cJSON_GetObjectItemCaseSensitive(v, value_kinds[i]) != NULL) { kind = i; found++; }
    }
    if (found != 1) {
        jc_error(e, path, found ? "invalid_value" : "missing_field",
                 "use exatamente um de \"var\", \"count\", \"random\", \"random_int\", \"choice\" ou \"prop\"");
        return false;
    }
    if (kind != 5 && cJSON_GetObjectItemCaseSensitive(v, "of") != NULL) {
        char op[MAX_ERROR_TEXT];
        jc_child_path(op, sizeof op, path, "of");
        jc_error(e, op, "wrong_context", "\"of\" só acompanha \"prop\": {\"prop\": \"y\", \"of\": \"id\"}");
    }
    bool ok = true;
    char kp[MAX_ERROR_TEXT];
    jc_child_path(kp, sizeof kp, path, value_kinds[kind]);
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(v, value_kinds[kind]);
    switch (kind) {
    case 0:
        out->kind = VALUE_VAR;
        out->ref = read_var_ref(v, "var", path, s, e);
        ok = out->ref >= 0;
        break;
    case 1:
        out->kind = VALUE_COUNT;
        out->ref = read_tag_ref(item, kp, s, e);
        ok = out->ref >= 0;
        break;
    case 2:
        out->kind = VALUE_RANDOM;
        ok = read_value_range(v, "random", path, min, max, false, out, e);
        break;
    case 3:
        out->kind = VALUE_RANDOM_INT;
        ok = read_value_range(v, "random_int", path, min, max, true, out, e);
        break;
    case 5:
        out->kind = VALUE_PROP;
        out->prop = read_prop_name(item, kp, e);
        ok = read_prop_of(v, path, s, &out->of, e) && out->prop >= 0;
        break;
    default: {
        out->kind = VALUE_CHOICE;
        int n = cJSON_IsArray(item) ? cJSON_GetArraySize(item) : -1;
        if (n < 1 || n > MAX_CHOICES) {
            jc_error(e, kp, "wrong_type", "esperado array com 1 a %d números, ex.: [-1, 1], veio %s",
                     MAX_CHOICES, cJSON_IsArray(item) ? "array com outro número de itens"
                                                      : jc_type_name(item));
            return false;
        }
        for (int i = 0; i < n; i++) {
            char ip[MAX_ERROR_TEXT];
            jc_index_path(ip, sizeof ip, kp, i);
            const cJSON *c = cJSON_GetArrayItem(item, i);
            if (!cJSON_IsNumber(c)) {
                jc_error(e, ip, "wrong_type", "esperado número, veio %s", jc_type_name(c));
                return false;
            }
            if (!isfinite(c->valuedouble) || c->valuedouble < min || c->valuedouble > max) {
                jc_error(e, ip, "out_of_range", "valor %g fora do intervalo [%g, %g]",
                         c->valuedouble, min, max);
                return false;
            }
            out->choices[out->choice_count++] = c->valuedouble;
        }
        break;
    }
    }
    ok &= jc_read_number(v, "mul", path, false, 1, -VAR_LIMIT, VAR_LIMIT, &out->mul, e);
    ok &= jc_read_number(v, "add", path, false, 0, -VAR_LIMIT, VAR_LIMIT, &out->add, e);
    return ok;
}

// obj[key] como valor. Ausente: erro se `required`, senão fica `fallback`.
static bool read_value(const cJSON *obj, const char *key, const char *path, const Scene *s,
                       bool required, double fallback, double min, double max, Value *out,
                       JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) {
        memset(out, 0, sizeof *out);
        out->mul = 1;
        out->a = fallback;
        if (required) jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado " VALUE_HINT);
        return !required;
    }
    return parse_value(v, p, s, min, max, out, e);
}

// obj[key] como par [x, y] de valores (cada item pode ser número ou objeto).
static bool read_value_pair(const cJSON *obj, const char *key, const char *path, const Scene *s,
                            bool required, const char *shape, Value out[2], JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    for (int i = 0; i < 2; i++) {
        memset(&out[i], 0, sizeof out[i]);
        out[i].mul = 1;
    }
    if (v == NULL) {
        if (required) jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado %s", shape);
        return !required;
    }
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != 2) {
        jc_error(e, p, "wrong_type", "esperado %s (cada item: " VALUE_HINT "), veio %s", shape,
                 cJSON_IsArray(v) ? "array com outro número de itens" : jc_type_name(v));
        return false;
    }
    bool ok = true;
    for (int i = 0; i < 2; i++) {
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, p, i);
        ok &= parse_value(cJSON_GetArrayItem(v, i), ip, s, -NUMBER_LIMIT, NUMBER_LIMIT, &out[i], e);
    }
    return ok;
}

// ---------------------------------------------------------------------------
// Condições
// ---------------------------------------------------------------------------

static const char *const op_names[] = {"eq", "ne", "lt", "lte", "gt", "gte", NULL};

static void parse_condition(const cJSON *item, const char *path, const Scene *s, Condition *c,
                            JsonErrors *e) {
    if (!cJSON_IsObject(item)) {
        jc_error(e, path, "wrong_type", "esperado objeto, ex.: {\"var\": \"pontos\", \"gte\": 5}, "
                 "{\"count\": \"tijolo\", \"eq\": 0}, {\"state\": \"jogo\"}, {\"action_held\": \"pular\"}, "
                 "{\"on_ground\": \"jogador\"} ou {\"prop\": \"y\", \"of\": \"jogador\", \"gt\": 400}, veio %s",
                 jc_type_name(item));
        return;
    }
    static const char *const keys[] = {"var", "count", "state", "action_held", "on_ground", "prop",
                                       "of", "eq", "ne", "lt", "lte", "gt", "gte", NULL};
    static const JcHint hints[] = {
        {"and", "não há operadores lógicos: todas as condições de \"if\" precisam valer; para "
                "\"ou\", escreva duas regras"},
        {"or", "não há \"or\": escreva duas regras, uma para cada condição"},
        {"not", "não há \"not\": use o operador oposto (eq/ne, lt/gte, gt/lte); para \"no ar\", "
                "{\"prop\": \"on_ground\", \"of\": \"id\", \"eq\": 0}"},
        {"tag", "para contar entidades use {\"count\": \"tag\", \"eq\": 0}"},
        {"value", "o valor vai no operador: {\"var\": \"x\", \"eq\": 3}"},
        {"op", "o operador é a chave: eq, ne, lt, lte, gt ou gte"},
        {"key_down", "use {\"action_held\": \"nome\"}"}, {"held", "use {\"action_held\": \"nome\"}"},
        {"action", "use {\"action_held\": \"nome\"} (ação segurada neste passo)"},
        {"action_pressed", "em condição use {\"action_held\": \"nome\"}; \"apertou agora\" é o evento "
                           "{\"action_pressed\"}"},
        {"grounded", "use {\"on_ground\": \"id\"}"},
        {NULL, NULL}};
    jc_check_keys_hint(item, path, keys, hints, e);
    static const char *const kinds[] = {"var", "count", "state", "action_held", "on_ground", "prop", NULL};
    int kind = -1, kinds_found = 0;
    for (int i = 0; kinds[i]; i++) {
        if (cJSON_GetObjectItemCaseSensitive(item, kinds[i]) != NULL) { kind = i; kinds_found++; }
    }
    if (kinds_found != 1) {
        jc_error(e, path, kinds_found > 0 ? "invalid_value" : "missing_field",
                 "use exatamente um de \"var\" (variável), \"count\" (quantas entidades com a tag), "
                 "\"state\" (estado atual), \"action_held\" (ação segurada), \"on_ground\" (entidade "
                 "no chão) ou \"prop\" (propriedade de entidade)");
        return;
    }
    char kp[MAX_ERROR_TEXT];
    jc_child_path(kp, sizeof kp, path, kinds[kind]);
    const cJSON *kv = cJSON_GetObjectItemCaseSensitive(item, kinds[kind]);
    if (kind != 5 && cJSON_GetObjectItemCaseSensitive(item, "of") != NULL) {
        char op[MAX_ERROR_TEXT];
        jc_child_path(op, sizeof op, path, "of");
        jc_error(e, op, "wrong_context", "\"of\" só acompanha \"prop\": {\"prop\": \"y\", \"of\": \"id\", \"gt\": 0}");
    }
    int found = 0;
    for (int i = 0; op_names[i]; i++) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(item, op_names[i]);
        if (v == NULL) continue;
        found++;
        c->op = (CompareOp)i;
        char vp[MAX_ERROR_TEXT];
        jc_child_path(vp, sizeof vp, path, op_names[i]);
        parse_value(v, vp, s, -VAR_LIMIT, VAR_LIMIT, &c->value, e);
    }
    // Condições sem operador: valem ou não valem.
    if (kind == 2 || kind == 3 || kind == 4) {
        if (kind == 2) {
            c->kind = COND_STATE;
            c->ref = read_state_value(kv, kp, s, e);
        } else if (kind == 3) {
            c->kind = COND_ACTION_HELD;
            c->ref = read_action_ref(item, "action_held", path, s, e);
        } else {
            c->kind = COND_ON_GROUND;
            if (cJSON_IsObject(kv)) {
                jc_error(e, kp, "wrong_type", "{\"tag\"} são várias entidades; use \"self\", \"a\", "
                         "\"b\" ou um id");
            } else if (value_ctx != NULL) {
                parse_target_value(kv, kp, s, value_ctx, &c->target, e);
            }
        }
        if (found) jc_error(e, path, "invalid_value", "{\"%s\": ...} não leva operador; vale quando %s",
                            kinds[kind], kind == 2 ? "o estado atual é esse"
                            : kind == 3 ? "a ação está apertada neste passo"
                            : "a entidade está apoiada num sólido (para o contrário: "
                              "{\"prop\": \"on_ground\", \"of\": \"id\", \"eq\": 0})");
        return;
    }
    if (kind == 0) {
        c->kind = COND_VAR;
        c->ref = read_var_ref(item, "var", path, s, e);
    } else if (kind == 1) {
        c->kind = COND_COUNT;
        c->ref = read_tag_ref(kv, kp, s, e);
    } else {
        c->kind = COND_PROP;
        c->prop = read_prop_name(kv, kp, e);
        read_prop_of(item, path, s, &c->target, e);
    }
    if (found != 1) {
        jc_error(e, path, found ? "invalid_value" : "missing_field",
                 "use exatamente um operador: eq, ne, lt, lte, gt, gte");
    }
}

// ---------------------------------------------------------------------------
// Alvos e ações
// ---------------------------------------------------------------------------

#define TARGET_HINT "\"a\", \"b\", \"self\", \"spawned\", um id ou {\"tag\": nome}"

// Alvo de uma ação: "a"/"b" (colisão), "self" (exits_window, timer),
// "spawned" (depois de um spawn na mesma regra), um id da cena ou
// {"tag": "nome"} (todas as entidades vivas com a tag).
static void parse_target_value(const cJSON *v, const char *path, const Scene *s,
                               const RuleContext *ctx, Target *t, JsonErrors *e) {
    if (cJSON_IsObject(v)) {
        static const char *const keys[] = {"tag", NULL};
        jc_check_keys(v, path, keys, e);
        const cJSON *tag = cJSON_GetObjectItemCaseSensitive(v, "tag");
        char tp[MAX_ERROR_TEXT];
        jc_child_path(tp, sizeof tp, path, "tag");
        t->kind = TARGET_TAG;
        if (tag == NULL) jc_error(e, tp, "missing_field", "campo obrigatório ausente; esperado nome de tag");
        else t->tag = read_tag_ref(tag, tp, s, e);
        return;
    }
    if (!cJSON_IsString(v)) {
        jc_error(e, path, "wrong_type", "esperado alvo (" TARGET_HINT "), veio %s", jc_type_name(v));
        return;
    }
    const char *name = v->valuestring;
    int ev = ctx->event;
    snprintf(t->id, sizeof t->id, "%s", name);
    if (strcmp(name, "a") == 0 || strcmp(name, "b") == 0) {
        t->kind = name[0] == 'a' ? TARGET_A : TARGET_B;
        if (ev != EVENT_COLLISION && ev >= 0) {
            jc_error(e, path, "wrong_context", "\"%s\" só existe em regras com evento "
                     "\"collision\" (é uma das entidades que colidiram)", name);
        }
        return;
    }
    if (strcmp(name, "self") == 0) {
        t->kind = TARGET_SELF;
        if (ev != EVENT_EXITS_WINDOW && ev != EVENT_TIMER && ev >= 0) {
            jc_error(e, path, "wrong_context", "\"self\" só existe em regras com evento "
                     "\"exits_window\" (a entidade que saiu) ou \"timer\" (a dona do timer)");
        }
        return;
    }
    if (strcmp(name, "spawned") == 0) {
        t->kind = TARGET_SPAWNED;
        if (!ctx->spawned) {
            jc_error(e, path, "wrong_context", "\"spawned\" é a entidade criada pelo último "
                     "\"spawn\" ANTES desta ação, na mesma lista \"do\"; ponha o spawn antes");
        }
        return;
    }
    t->kind = TARGET_ID;
    if (find_entity(s, name) >= 0) return;
    int n = 0;
    if (ev == EVENT_COLLISION) { names_buf[n++] = "a"; names_buf[n++] = "b"; }
    if (ev == EVENT_EXITS_WINDOW || ev == EVENT_TIMER) names_buf[n++] = "self";
    if (ctx->spawned) names_buf[n++] = "spawned";
    for (int i = 0; i < s->entity_count && n < MAX_SCENE_ENTITIES; i++) names_buf[n++] = s->entities[i].id;
    if (s->tag_count > 0 && find_tag(s, name) >= 0) {
        jc_error(e, path, "unknown_reference", "alvo \"%s\" não é id de entidade, mas é uma tag; "
                 "para todas com a tag use {\"tag\": \"%s\"}", name, name);
        return;
    }
    jc_unknown_reference(e, path, "alvo", name, "\"a\"/\"b\" em collision, \"self\" em "
                         "exits_window/timer, \"spawned\", id de $.entities ou {\"tag\": nome}",
                         names_buf, n);
}

static void parse_target(const cJSON *obj, const char *key, const char *path, const Scene *s,
                         const RuleContext *ctx, Target *t, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) {
        jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado alvo (" TARGET_HINT ")");
        return;
    }
    parse_target_value(v, p, s, ctx, t, e);
}

static const char *const do_names[] = {"add_var", "set_var", "destroy", "spawn", "set_position",
                                       "set_velocity", "reflect", "random_velocity", "restart",
                                       "move", "add_velocity", "start_timer", "set_state", "hide",
                                       "show", "rotate", "set_rotation", "add_velocity_forward", NULL};

// Ações que costumam ser inventadas -> a ação certa.
static const JcHint do_hints[] = {
    {"delay", "não há atraso direto; use start_timer e uma regra com o evento {\"timer\": nome}"},
    {"wait", "não há espera; use start_timer e uma regra com o evento {\"timer\": nome}"},
    {"after", "use start_timer e uma regra com o evento {\"timer\": nome}"},
    {"timer", "use start_timer {\"target\", \"timer\", \"ticks\"}"},
    {"lifetime", "use \"lifetime\" no prefab ou no spawn"},
    {"follow", "não há ação \"follow\"; para ficar presa a outra entidade use o campo \"attach_to\" "
               "na entidade; para a câmera, \"camera\": {\"follow\": \"id\"} na raiz"},
    {"camera_follow", "a câmera fica na raiz da cena: \"camera\": {\"follow\": \"id\", \"bounds\": "
                      "[x_min, y_min, x_max, y_max]}"},
    {"camera", "a câmera fica na raiz da cena: \"camera\": {\"follow\": \"id\"}"},
    {"turn", "use rotate {\"target\", \"by\": graus}"}, {"spin", "use rotate {\"target\", \"by\": graus}"},
    {"add_rotation", "use rotate {\"target\", \"by\": graus}"},
    {"thrust", "use add_velocity_forward {\"target\", \"speed\": n}"},
    {"accelerate", "use add_velocity_forward {\"target\", \"speed\": n}"},
    {"move_forward", "use add_velocity_forward {\"target\", \"speed\": n}"},
    {"jump", "use set_velocity {\"target\", \"y\": -500} com a condição {\"on_ground\": \"id\"}"},
    {"set_velocity_x", "use set_velocity {\"target\", \"x\": VALOR}"},
    {"set_velocity_y", "use set_velocity {\"target\", \"y\": VALOR}"},
    {"gravity", "use \"body\": {\"gravity\": 900} na entidade"},
    {"visible", "use as ações hide e show"}, {"set_visible", "use as ações hide e show"},
    {"teleport", "use set_position"}, {"move_to", "use set_position"},
    {"move_by", "use move {\"target\", \"by\": [dx, dy]}"}, {"translate", "use move"},
    {"state", "use set_state"}, {"change_state", "use set_state"}, {"goto", "use set_state"},
    {"create", "use spawn"}, {"instantiate", "use spawn"}, {"remove", "use destroy"},
    {"kill", "use destroy"}, {"delete", "use destroy"}, {"bounce", "use reflect"},
    {"if", "não há if/then dentro de \"do\": escreva outra regra com o mesmo \"when\", as condições "
           "em \"if\" e as ações em \"do\""},
    {"then", "não há if/then dentro de \"do\": escreva outra regra com o mesmo \"when\", as condições "
             "em \"if\" e as ações em \"do\""},
    {NULL, NULL}};

// "free_cell": {"grid": [cols, rows], "cell": 20, "avoid_tag": "cauda" ou
// ["cauda", "cabeca"], "origin": [x, y]} — casa livre sorteada (world.c).
static void parse_free_cell(const cJSON *v, const char *path, const Scene *s, RuleAction *a,
                            JsonErrors *e) {
    const cJSON *fc = sc_get_object(v, "free_cell", path, false, "objeto { \"grid\": [colunas, linhas], "
                                    "\"cell\": tamanho, \"avoid_tag\": tag ou [tags] }", e);
    if (fc == NULL) return;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, "free_cell");
    static const char *const keys[] = {"grid", "cell", "avoid_tag", "origin", NULL};
    jc_check_keys(fc, p, keys, e);
    FreeCell *f = &a->free_cell;
    a->has_free_cell = true;
    double g[2] = {1, 1};
    if (jc_read_numbers(fc, "grid", p, true, 2, g, MAX_FREE_GRID, g, "[colunas, linhas]", e)) {
        char gp[MAX_ERROR_TEXT];
        jc_child_path(gp, sizeof gp, p, "grid");
        if (g[0] != floor(g[0]) || g[1] != floor(g[1]))
            jc_error(e, gp, "not_integer", "colunas e linhas são inteiros");
        else if (g[0] < 1 || g[1] < 1)
            jc_error(e, gp, "out_of_range", "colunas e linhas de 1 a %d", MAX_FREE_GRID);
    }
    f->cols = (int)g[0];
    f->rows = (int)g[1];
    sc_read_float(fc, "cell", p, true, 1, 1, 10000, &f->cell, e);
    sc_read_pair(fc, "origin", p, false, "[x, y]", &f->origin_x, &f->origin_y, e);
    // avoid_tag: uma tag ou lista de tags. Ausente = qualquer casa serve.
    const cJSON *avoid = cJSON_GetObjectItemCaseSensitive(fc, "avoid_tag");
    if (avoid == NULL) return;
    char ap[MAX_ERROR_TEXT];
    jc_child_path(ap, sizeof ap, p, "avoid_tag");
    if (cJSON_IsString(avoid)) {
        int t = read_tag_ref(avoid, ap, s, e);
        if (t >= 0) f->avoid = 1u << t;
        return;
    }
    if (!cJSON_IsArray(avoid) || cJSON_GetArraySize(avoid) == 0) {
        jc_error(e, ap, "wrong_type", "esperado tag ou array não vazio de tags, veio %s", jc_type_name(avoid));
        return;
    }
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, avoid) {
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, ap, i++);
        int t = read_tag_ref(item, ip, s, e);
        if (t >= 0) f->avoid |= 1u << t;
    }
}

static void parse_spawn(const cJSON *v, const char *p, const Scene *s, const RuleContext *ctx,
                        RuleAction *a, JsonErrors *e) {
    static const char *const keys[] = {"prefab", "at", "position", "free_cell", "offset", "random_offset",
                                       "velocity", "lifetime", "forward_speed", "forward_offset", NULL};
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
    bool has_cell = cJSON_GetObjectItemCaseSensitive(v, "free_cell") != NULL;
    if (has_at + has_pos + has_cell != 1) {
        jc_error(e, p, (has_at + has_pos + has_cell) ? "invalid_value" : "missing_field",
                 "use exatamente um de \"at\" (alvo), \"position\": [x, y] ou \"free_cell\"");
    }
    a->has_at = has_at;
    if (has_at) parse_target(v, "at", p, s, ctx, &a->target, e);
    read_value_pair(v, "position", p, s, false, "[x, y]", a->pos, e);
    parse_free_cell(v, p, s, a, e);
    // Direção da rotação do "at": velocidade e deslocamento "para a frente".
    a->has_forward_speed = cJSON_GetObjectItemCaseSensitive(v, "forward_speed") != NULL;
    a->has_forward_offset = cJSON_GetObjectItemCaseSensitive(v, "forward_offset") != NULL;
    read_value(v, "forward_speed", p, s, false, 0, -NUMBER_LIMIT, NUMBER_LIMIT, &a->forward_speed, e);
    read_value(v, "forward_offset", p, s, false, 0, -NUMBER_LIMIT, NUMBER_LIMIT, &a->forward_offset, e);
    if ((a->has_forward_speed || a->has_forward_offset) && !has_at) {
        jc_error(e, p, "wrong_context", "\"forward_speed\" e \"forward_offset\" usam a rotação do "
                 "\"at\"; use \"at\": alvo");
    }
    if (a->has_forward_speed && cJSON_GetObjectItemCaseSensitive(v, "velocity") != NULL) {
        jc_error(e, p, "invalid_value", "use \"velocity\" ou \"forward_speed\", não os dois");
    }
    read_value_pair(v, "offset", p, s, false, "[dx, dy]", a->offset, e);
    a->has_velocity = cJSON_GetObjectItemCaseSensitive(v, "velocity") != NULL;
    read_value_pair(v, "velocity", p, s, false, "[vx, vy]", a->vel, e);
    a->has_lifetime = cJSON_GetObjectItemCaseSensitive(v, "lifetime") != NULL;
    read_value(v, "lifetime", p, s, false, 0, 1, 10000000, &a->lifetime, e);
    const cJSON *ro = sc_get_object(v, "random_offset", p, false,
                                    "objeto { \"x\": [min, max], \"y\": [min, max] }", e);
    if (ro != NULL) {
        char rp[MAX_ERROR_TEXT];
        jc_child_path(rp, sizeof rp, p, "random_offset");
        static const char *const rkeys[] = {"x", "y", NULL};
        jc_check_keys(ro, rp, rkeys, e);
        a->has_random = true;
        // x e y são opcionais: o que faltar não muda (faixa [0, 0]).
        read_range(ro, "x", rp, false, a->range_x, e);
        read_range(ro, "y", rp, false, a->range_y, e);
    }
}

// reflect: "axis" (x, y ou auto) e "angle_from_offset" opcional.
static void parse_reflect(const cJSON *v, const char *p, const Scene *s, const RuleContext *ctx,
                          RuleAction *a, JsonErrors *e) {
    static const char *const keys[] = {"target", "axis", "angle_from_offset", NULL};
    jc_check_keys(v, p, keys, e);
    parse_target(v, "target", p, s, ctx, &a->target, e);
    char axis[8];
    char ap[MAX_ERROR_TEXT];
    jc_child_path(ap, sizeof ap, p, "axis");
    if (jc_read_string(v, "axis", p, true, "", axis, sizeof axis, e)) {
        if (strcmp(axis, "x") == 0) a->axis = AXIS_X;
        else if (strcmp(axis, "y") == 0) a->axis = AXIS_Y;
        else if (strcmp(axis, "auto") == 0) a->axis = AXIS_AUTO;
        else jc_error(e, ap, "invalid_value", "esperado \"x\", \"y\" ou \"auto\"");
    }
    sc_read_float(v, "angle_from_offset", p, false, 0, 1, 89, &a->max_angle, e);
    // "auto" e o ângulo precisam da outra entidade da colisão.
    bool needs_pair = a->axis == AXIS_AUTO || a->max_angle > 0;
    bool pair_ok = (ctx->event == EVENT_COLLISION || ctx->event < 0) &&
                   (a->target.kind == TARGET_A || a->target.kind == TARGET_B);
    if (needs_pair && !pair_ok) {
        jc_error(e, a->axis == AXIS_AUTO ? ap : p, "wrong_context", "\"axis\": \"auto\" e "
                 "\"angle_from_offset\" só valem em regra \"collision\" com alvo \"a\" ou \"b\" "
                 "(usam a caixa da outra entidade)");
    }
}

static void parse_rule_action(const cJSON *item, const char *path, Scene *s, RuleContext *ctx,
                              RuleAction *a, JsonErrors *e) {
    // {"if": ..., "then": [...]} dentro de "do": erro comum, com explicação própria
    // (senão viraria só "objeto com outro número de chaves").
    const char *nested = cJSON_GetObjectItemCaseSensitive(item, "if") != NULL     ? "if"
                         : cJSON_GetObjectItemCaseSensitive(item, "then") != NULL ? "then" : NULL;
    if (cJSON_IsObject(item) && nested != NULL) {
        char np[MAX_ERROR_TEXT];
        jc_child_path(np, sizeof np, path, nested);
        jc_error(e, np, "unknown_field", "não há if/then dentro de \"do\": escreva outra regra com o "
                 "mesmo \"when\", as condições em \"if\" e estas ações em \"do\". Ex.: {\"when\": "
                 "{\"collision\": [\"jogador\", \"inimigo\"]}, \"if\": [{\"var\": \"x\", \"eq\": 1}], "
                 "\"do\": [{\"destroy\": \"b\"}]}");
        return;
    }
    const cJSON *v = NULL;
    int kind = single_key(item, path, "ação", do_names, do_hints, &v, e);
    if (kind < 0) return;
    a->kind = (DoKind)kind;
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, do_names[kind]);

    // Ações cujo valor não é objeto.
    switch (a->kind) {
    case DO_DESTROY:
    case DO_HIDE:
    case DO_SHOW:
        parse_target_value(v, p, s, ctx, &a->target, e);
        return;
    case DO_RESTART:
        if (!cJSON_IsTrue(v)) jc_error(e, p, "invalid_value", "esperado true");
        return;
    case DO_SET_STATE:
        a->state = read_state_value(v, p, s, e);
        return;
    default:
        break;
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
        read_value(v, "value", p, s, true, 0, -VAR_LIMIT, VAR_LIMIT, &a->value, e);
        break;
    }
    case DO_SPAWN:
        parse_spawn(v, p, s, ctx, a, e);
        ctx->spawned = true;  // daqui em diante "spawned" é esta entidade
        break;
    case DO_SET_POSITION:
        if (cJSON_GetObjectItemCaseSensitive(v, "free_cell") != NULL) {
            // Posição numa casa livre de grade, no lugar de "position".
            static const char *const keys[] = {"target", "position", "free_cell", NULL};
            jc_check_keys(v, p, keys, e);
            parse_target(v, "target", p, s, ctx, &a->target, e);
            parse_free_cell(v, p, s, a, e);
            if (cJSON_GetObjectItemCaseSensitive(v, "position") != NULL)
                jc_error(e, p, "invalid_value", "use \"position\" ou \"free_cell\", não os dois");
            break;
        }
        /* fall through */
    case DO_SET_VELOCITY:
    case DO_MOVE:
    case DO_ADD_VELOCITY: {
        bool per_axis = (a->kind == DO_SET_VELOCITY || a->kind == DO_ADD_VELOCITY) &&
                        (cJSON_GetObjectItemCaseSensitive(v, "x") != NULL ||
                         cJSON_GetObjectItemCaseSensitive(v, "y") != NULL);
        if (per_axis) {
            // Um eixo só: {"target", "x": VALOR} e/ou {"y": VALOR}; o outro não muda.
            static const char *const keys[] = {"target", "x", "y", NULL};
            jc_check_keys(v, p, keys, e);
            parse_target(v, "target", p, s, ctx, &a->target, e);
            static const char *const axes[] = {"x", "y"};
            for (int i = 0; i < 2; i++) {
                a->axis_on[i] = cJSON_GetObjectItemCaseSensitive(v, axes[i]) != NULL;
                read_value(v, axes[i], p, s, false, 0, -NUMBER_LIMIT, NUMBER_LIMIT, &a->pos[i], e);
            }
            const char *pair = a->kind == DO_SET_VELOCITY ? "velocity" : "by";
            if (cJSON_GetObjectItemCaseSensitive(v, pair) != NULL)
                jc_error(e, p, "invalid_value", "use \"%s\": [x, y] ou \"x\"/\"y\" separados, não os dois", pair);
            break;
        }
        a->axis_on[0] = a->axis_on[1] = true;
        // Mesmo formato: alvo + par de valores, com o nome do par mudando.
        const char *field = a->kind == DO_SET_POSITION ? "position"
                            : a->kind == DO_SET_VELOCITY ? "velocity" : "by";
        const char *shape = a->kind == DO_SET_POSITION ? "[x, y]"
                            : a->kind == DO_SET_VELOCITY ? "[vx, vy]" : "[dx, dy]";
        const char *keys[] = {"target", field, a->kind == DO_SET_POSITION ? "free_cell" : NULL, NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ctx, &a->target, e);
        read_value_pair(v, field, p, s, true, shape, a->pos, e);
        break;
    }
    case DO_REFLECT:
        parse_reflect(v, p, s, ctx, a, e);
        break;
    case DO_RANDOM_VELOCITY: {
        static const char *const keys[] = {"target", "x", "y", NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ctx, &a->target, e);
        read_range(v, "x", p, true, a->range_x, e);
        read_range(v, "y", p, true, a->range_y, e);
        break;
    }
    case DO_ROTATE:
    case DO_SET_ROTATION: {
        // rotate: soma "by" graus; set_rotation: muda para "angle" graus.
        const char *field = a->kind == DO_ROTATE ? "by" : "angle";
        const char *keys[] = {"target", field, NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ctx, &a->target, e);
        read_value(v, field, p, s, true, 0, -360000, 360000, &a->value, e);
        break;
    }
    case DO_ADD_VELOCITY_FORWARD: {
        static const char *const keys[] = {"target", "speed", "max_speed", NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ctx, &a->target, e);
        read_value(v, "speed", p, s, true, 0, -NUMBER_LIMIT, NUMBER_LIMIT, &a->forward_speed, e);
        a->has_max_speed = cJSON_GetObjectItemCaseSensitive(v, "max_speed") != NULL;
        read_value(v, "max_speed", p, s, false, 0, 0, NUMBER_LIMIT, &a->max_speed, e);
        break;
    }
    case DO_START_TIMER: {
        static const char *const keys[] = {"target", "timer", "ticks", NULL};
        jc_check_keys(v, p, keys, e);
        parse_target(v, "target", p, s, ctx, &a->target, e);
        char name[MAX_NAME];
        if (read_name(v, "timer", p, name, e)) {
            char tp[MAX_ERROR_TEXT];
            jc_child_path(tp, sizeof tp, p, "timer");
            if (check_name(name, tp, "timer", e)) a->timer = add_timer(s, name, tp, e);
        }
        read_value(v, "ticks", p, s, true, 1, 1, 10000000, &a->value, e);
        break;
    }
    default:
        break;
    }
}

static const JcHint rule_hints[] = {
    {"state", "use \"active_in\": [estados] ou a condição {\"state\": nome} em \"if\""},
    {"states", "use \"active_in\": [estados]"},
    {"else", "não há \"else\": escreva outra regra com a condição oposta"},
    {"delay", "use a ação start_timer e uma regra com o evento {\"timer\": nome}"},
    {"then", "as ações vão em \"do\""}, {"actions", "as ações vão em \"do\""},
    {"conditions", "as condições vão em \"if\""}, {"event", "o evento vai em \"when\""},
    {NULL, NULL}};

static void parse_rule(const cJSON *item, const char *path, Scene *s, Rule *r, JsonErrors *e) {
    if (!cJSON_IsObject(item)) {
        jc_error(e, path, "wrong_type", "esperado objeto { \"when\", \"if\", \"do\" }, veio %s",
                 jc_type_name(item));
        return;
    }
    static const char *const keys[] = {"when", "if", "do", "active_in", NULL};
    jc_check_keys_hint(item, path, keys, rule_hints, e);
    // Mesmo com evento inválido, as ações são conferidas, para mostrar todos
    // os erros de uma vez. Se o evento é conhecido (ou dá para adivinhar
    // pelo nome errado), o contexto das ações ("a", "b", "self") é conferido
    // com ele; se não, fica "desconhecido" (-1) e esses alvos não são
    // acusados, para não gerar erros que são só consequência.
    RuleContext ctx = {-1, false};
    value_ctx = &ctx;  // valores {"prop"} desta regra conferem o alvo com ela
    if (!parse_event(item, path, s, &r->when, &ctx.event, e)) r->when.kind = (EventKind)-1;
    r->active_in = read_active_in(item, path, s, e);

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
            ra->var = ra->prefab = ra->timer = ra->state = -1;
            parse_rule_action(a, ap, s, &ctx, ra, e);
        }
    }
    value_ctx = NULL;
}

// Antes das regras: registra os nomes de timer usados em start_timer, para
// que uma regra {"timer": nome} possa vir antes da regra que inicia o timer.
static void collect_timers(const cJSON *rules, Scene *s, JsonErrors *e) {
    const cJSON *rule;
    cJSON_ArrayForEach(rule, rules) {
        const cJSON *acts = cJSON_GetObjectItemCaseSensitive(rule, "do");
        const cJSON *a;
        cJSON_ArrayForEach(a, acts) {
            const cJSON *st = cJSON_GetObjectItemCaseSensitive(a, "start_timer");
            const cJSON *name = cJSON_GetObjectItemCaseSensitive(st, "timer");
            // Nome inválido é acusado depois, na leitura da ação.
            if (cJSON_IsString(name) && name->valuestring[0] && strlen(name->valuestring) < MAX_NAME &&
                strchr(name->valuestring, '#') == NULL)
                add_timer(s, name->valuestring, "$.rules", e);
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
    collect_timers(list, s, e);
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
    parse_states(root, s, e);
    parse_prefabs(root, s, e);
    parse_entities(root, s, e);
    check_attachments(root, s, e);
    parse_camera(root, s, e);
    parse_rules(root, s, e);
}

// scene.c — lê o JSON da cena, valida e preenche a struct Scene.
//
// Regras do validador (pensadas para quem gera a cena automaticamente):
//   * Campo desconhecido é erro. Um erro de digitação ("positon") não pode
//     passar em silêncio.
//   * Tipo errado é erro, com o tipo esperado na mensagem.
//   * Os erros são acumulados: a gente mostra todos de uma vez, não só o
//     primeiro, para que a correção aconteça numa rodada só.
#include "scene.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

// ---------------------------------------------------------------------------
// Registro de erros
// ---------------------------------------------------------------------------

static void add_error(SceneErrors *e, const char *path, const char *fmt, ...) {
    if (e->count >= MAX_ERRORS) return;
    SceneError *err = &e->items[e->count++];
    snprintf(err->path, sizeof err->path, "%s", path);
    va_list args;
    va_start(args, fmt);
    vsnprintf(err->message, sizeof err->message, fmt, args);
    va_end(args);
}

// Monta o caminho de um campo filho: "$.window" + "width" -> "$.window.width"
static void child_path(char *out, size_t n, const char *parent, const char *key) {
    snprintf(out, n, "%s.%s", parent, key);
}

static void index_path(char *out, size_t n, const char *parent, int index) {
    snprintf(out, n, "%s[%d]", parent, index);
}

static const char *json_type_name(const cJSON *v) {
    if (v == NULL) return "nada";
    if (cJSON_IsObject(v)) return "objeto";
    if (cJSON_IsArray(v)) return "array";
    if (cJSON_IsString(v)) return "texto";
    if (cJSON_IsNumber(v)) return "número";
    if (cJSON_IsBool(v)) return "booleano";
    if (cJSON_IsNull(v)) return "null";
    return "desconhecido";
}

// ---------------------------------------------------------------------------
// Leitores de campo. Cada um confere o tipo e registra erro se não bater.
// `required` diz se a ausência do campo é erro ou se vale o valor padrão.
// ---------------------------------------------------------------------------

// Confere se o objeto só tem as chaves permitidas.
static void check_keys(const cJSON *obj, const char *path, const char *const *allowed,
                       SceneErrors *e) {
    const cJSON *item;
    cJSON_ArrayForEach(item, obj) {
        bool ok = false;
        for (int i = 0; allowed[i] != NULL; i++) {
            if (strcmp(item->string, allowed[i]) == 0) { ok = true; break; }
        }
        if (!ok) {
            char p[MAX_ERROR_TEXT];
            child_path(p, sizeof p, path, item->string);
            char list[MAX_ERROR_TEXT] = "";
            for (int i = 0; allowed[i] != NULL; i++) {
                strncat(list, i ? ", " : "", sizeof list - strlen(list) - 1);
                strncat(list, allowed[i], sizeof list - strlen(list) - 1);
            }
            add_error(e, p, "campo desconhecido; campos aceitos aqui: %s", list);
        }
    }
}

static bool read_number(const cJSON *obj, const char *key, const char *path, bool required,
                        float fallback, float *out, SceneErrors *e) {
    char p[MAX_ERROR_TEXT];
    child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) {
        *out = fallback;
        if (required) add_error(e, p, "campo obrigatório ausente; esperado um número");
        return !required;
    }
    if (!cJSON_IsNumber(v)) {
        add_error(e, p, "esperado número, veio %s", json_type_name(v));
        return false;
    }
    *out = (float)v->valuedouble;
    return true;
}

static bool read_int_range(const cJSON *obj, const char *key, const char *path, bool required,
                           int fallback, int min, int max, int *out, SceneErrors *e) {
    char p[MAX_ERROR_TEXT];
    child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) {
        *out = fallback;
        if (required) add_error(e, p, "campo obrigatório ausente; esperado inteiro entre %d e %d", min, max);
        return !required;
    }
    if (!cJSON_IsNumber(v) || v->valuedouble != (double)(int)v->valuedouble) {
        add_error(e, p, "esperado inteiro, veio %s", json_type_name(v));
        return false;
    }
    int n = (int)v->valuedouble;
    if (n < min || n > max) {
        add_error(e, p, "valor %d fora do intervalo [%d, %d]", n, min, max);
        return false;
    }
    *out = n;
    return true;
}

static bool read_string(const cJSON *obj, const char *key, const char *path, bool required,
                        const char *fallback, char *out, size_t out_size, SceneErrors *e) {
    char p[MAX_ERROR_TEXT];
    child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) {
        snprintf(out, out_size, "%s", fallback);
        if (required) add_error(e, p, "campo obrigatório ausente; esperado texto");
        return !required;
    }
    if (!cJSON_IsString(v)) {
        add_error(e, p, "esperado texto, veio %s", json_type_name(v));
        return false;
    }
    if (strlen(v->valuestring) >= out_size) {
        add_error(e, p, "texto longo demais (máximo %d caracteres)", (int)out_size - 1);
        return false;
    }
    snprintf(out, out_size, "%s", v->valuestring);
    return true;
}

// Lê um array de exatamente `n` números. Ex.: posição [x, y].
static bool read_numbers(const cJSON *obj, const char *key, const char *path, bool required,
                         int n, const float *fallback, float *out, const char *shape,
                         SceneErrors *e) {
    char p[MAX_ERROR_TEXT];
    child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    for (int i = 0; i < n; i++) out[i] = fallback[i];
    if (v == NULL) {
        if (required) add_error(e, p, "campo obrigatório ausente; esperado %s", shape);
        return !required;
    }
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) != n) {
        add_error(e, p, "esperado %s, veio %s", shape, json_type_name(v));
        return false;
    }
    for (int i = 0; i < n; i++) {
        const cJSON *item = cJSON_GetArrayItem(v, i);
        if (!cJSON_IsNumber(item)) {
            char ip[MAX_ERROR_TEXT];
            index_path(ip, sizeof ip, p, i);
            add_error(e, ip, "esperado número, veio %s", json_type_name(item));
            return false;
        }
        out[i] = (float)item->valuedouble;
    }
    return true;
}

// Cor: [r, g, b] ou [r, g, b, a], cada um inteiro de 0 a 255.
static bool read_color(const cJSON *obj, const char *key, const char *path,
                       SceneColor fallback, SceneColor *out, SceneErrors *e) {
    char p[MAX_ERROR_TEXT];
    child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    *out = fallback;
    if (v == NULL) return true;
    int size = cJSON_IsArray(v) ? cJSON_GetArraySize(v) : -1;
    if (size != 3 && size != 4) {
        add_error(e, p, "esperado [r, g, b] ou [r, g, b, a] com inteiros de 0 a 255, veio %s",
                  json_type_name(v));
        return false;
    }
    unsigned char c[4] = {0, 0, 0, 255};
    for (int i = 0; i < size; i++) {
        const cJSON *item = cJSON_GetArrayItem(v, i);
        double d = cJSON_IsNumber(item) ? item->valuedouble : -1;
        if (d < 0 || d > 255 || d != (double)(int)d) {
            char ip[MAX_ERROR_TEXT];
            index_path(ip, sizeof ip, p, i);
            add_error(e, ip, "esperado inteiro de 0 a 255");
            return false;
        }
        c[i] = (unsigned char)d;
    }
    *out = (SceneColor){c[0], c[1], c[2], c[3]};
    return true;
}

// ---------------------------------------------------------------------------
// Utilidades de arquivo
// ---------------------------------------------------------------------------

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)size + 1);
    if (buf == NULL) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f == NULL) return false;
    fclose(f);
    return true;
}

// Caminhos de imagem são relativos à pasta onde está o arquivo da cena.
static void resolve_path(char *out, size_t n, const char *scene_file, const char *rel) {
    if (rel[0] == '/') { snprintf(out, n, "%s", rel); return; }
    const char *slash = strrchr(scene_file, '/');
    if (slash == NULL) { snprintf(out, n, "%s", rel); return; }
    int dir_len = (int)(slash - scene_file);
    snprintf(out, n, "%.*s/%s", dir_len, scene_file, rel);
}

// Linha e coluna de uma posição no texto, para erros de sintaxe.
static void line_col(const char *text, const char *at, int *line, int *col) {
    *line = 1; *col = 1;
    for (const char *c = text; c < at && *c; c++) {
        if (*c == '\n') { (*line)++; *col = 1; } else { (*col)++; }
    }
}

// ---------------------------------------------------------------------------
// Partes da cena
// ---------------------------------------------------------------------------

static void parse_window(const cJSON *root, Scene *s, SceneErrors *e) {
    const char *path = "$.window";
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(root, "window");
    if (!cJSON_IsObject(w)) {
        add_error(e, path, w ? "esperado objeto, veio %s" : "campo obrigatório ausente; esperado objeto",
                  json_type_name(w));
        return;
    }
    static const char *const keys[] = {"width", "height", "title", "background", NULL};
    check_keys(w, path, keys, e);
    read_int_range(w, "width", path, true, 800, 64, 8192, &s->width, e);
    read_int_range(w, "height", path, true, 450, 64, 8192, &s->height, e);
    read_string(w, "title", path, false, "engine", s->title, sizeof s->title, e);
    read_color(w, "background", path, (SceneColor){0, 0, 0, 255}, &s->background, e);
}

static void parse_sprites(const cJSON *root, const char *scene_file, Scene *s, SceneErrors *e) {
    const char *path = "$.sprites";
    const cJSON *sprites = cJSON_GetObjectItemCaseSensitive(root, "sprites");
    if (sprites == NULL) return;  // cena sem imagens é válida (mas nada será desenhado)
    if (!cJSON_IsObject(sprites)) {
        add_error(e, path, "esperado objeto { \"nome\": \"arquivo.png\" }, veio %s",
                  json_type_name(sprites));
        return;
    }
    const cJSON *item;
    cJSON_ArrayForEach(item, sprites) {
        char p[MAX_ERROR_TEXT];
        child_path(p, sizeof p, path, item->string);
        if (s->sprite_count >= MAX_SPRITES) {
            add_error(e, p, "sprites demais (máximo %d)", MAX_SPRITES);
            return;
        }
        if (!cJSON_IsString(item)) {
            add_error(e, p, "esperado texto com o caminho da imagem, veio %s", json_type_name(item));
            continue;
        }
        if (strlen(item->string) >= MAX_NAME) {
            add_error(e, p, "nome longo demais (máximo %d caracteres)", MAX_NAME - 1);
            continue;
        }
        SpriteDef *def = &s->sprites[s->sprite_count];
        snprintf(def->name, sizeof def->name, "%s", item->string);
        resolve_path(def->path, sizeof def->path, scene_file, item->valuestring);
        if (!file_exists(def->path)) {
            add_error(e, p, "arquivo de imagem não encontrado: %s", def->path);
        }
        // Registra o nome mesmo com erro, para as entidades que usam este
        // sprite não gerarem um segundo erro ("não declarado") enganoso.
        s->sprite_count++;
    }
}

static int find_sprite(const Scene *s, const char *name) {
    for (int i = 0; i < s->sprite_count; i++) {
        if (strcmp(s->sprites[i].name, name) == 0) return i;
    }
    return -1;
}

static void parse_entity(const cJSON *obj, const char *path, Scene *s, Entity *ent,
                         SceneErrors *e) {
    static const char *const keys[] = {"id", "sprite", "position", "velocity", "scale",
                                       "rotation", "tint", "input", NULL};
    check_keys(obj, path, keys, e);

    read_string(obj, "id", path, true, "", ent->id, sizeof ent->id, e);

    char sprite_name[MAX_NAME];
    if (read_string(obj, "sprite", path, true, "", sprite_name, sizeof sprite_name, e)) {
        ent->sprite = find_sprite(s, sprite_name);
        if (ent->sprite < 0) {
            char p[MAX_ERROR_TEXT];
            child_path(p, sizeof p, path, "sprite");
            add_error(e, p, "sprite \"%s\" não foi declarado em $.sprites", sprite_name);
        }
    }

    float pos[2], vel[2];
    static const float zero2[2] = {0, 0};
    read_numbers(obj, "position", path, true, 2, zero2, pos, "[x, y]", e);
    read_numbers(obj, "velocity", path, false, 2, zero2, vel, "[vx, vy]", e);
    ent->x = pos[0]; ent->y = pos[1];
    ent->vx = vel[0]; ent->vy = vel[1];

    read_number(obj, "scale", path, false, 1.0f, &ent->scale, e);
    read_number(obj, "rotation", path, false, 0.0f, &ent->rotation, e);
    read_color(obj, "tint", path, (SceneColor){255, 255, 255, 255}, &ent->tint, e);

    // "input": { "speed": 200 } — liga o controle pelo teclado (setas ou WASD).
    const cJSON *input = cJSON_GetObjectItemCaseSensitive(obj, "input");
    ent->has_input = false;
    if (input != NULL) {
        char p[MAX_ERROR_TEXT];
        child_path(p, sizeof p, path, "input");
        if (!cJSON_IsObject(input)) {
            add_error(e, p, "esperado objeto { \"speed\": número }, veio %s", json_type_name(input));
        } else {
            static const char *const input_keys[] = {"speed", NULL};
            check_keys(input, p, input_keys, e);
            ent->has_input = read_number(input, "speed", p, true, 0, &ent->input_speed, e);
        }
    }
}

static void parse_entities(const cJSON *root, Scene *s, SceneErrors *e) {
    const char *path = "$.entities";
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(root, "entities");
    if (!cJSON_IsArray(list)) {
        add_error(e, path, list ? "esperado array, veio %s" : "campo obrigatório ausente; esperado array",
                  json_type_name(list));
        return;
    }
    int i = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        char p[MAX_ERROR_TEXT];
        index_path(p, sizeof p, path, i);
        if (s->entity_count >= MAX_ENTITIES) {
            add_error(e, p, "entidades demais (máximo %d)", MAX_ENTITIES);
            return;
        }
        if (!cJSON_IsObject(item)) {
            add_error(e, p, "esperado objeto, veio %s", json_type_name(item));
        } else {
            Entity *ent = &s->entities[s->entity_count];
            memset(ent, 0, sizeof *ent);
            parse_entity(item, p, s, ent, e);
            // id repetido é erro: o id é como a cena (e a IA) se refere à entidade.
            for (int j = 0; j < s->entity_count; j++) {
                if (ent->id[0] && strcmp(s->entities[j].id, ent->id) == 0) {
                    char ip[MAX_ERROR_TEXT];
                    child_path(ip, sizeof ip, p, "id");
                    add_error(e, ip, "id \"%s\" repetido (já usado em $.entities[%d])", ent->id, j);
                }
            }
            s->entity_count++;
        }
        i++;
    }
}

// ---------------------------------------------------------------------------
// Entrada pública
// ---------------------------------------------------------------------------

bool scene_load(const char *file_path, Scene *out, SceneErrors *errors) {
    memset(out, 0, sizeof *out);
    errors->count = 0;

    char *text = read_file(file_path);
    if (text == NULL) {
        add_error(errors, "$", "não foi possível abrir o arquivo %s", file_path);
        return false;
    }

    cJSON *root = cJSON_Parse(text);
    if (root == NULL) {
        int line, col;
        line_col(text, cJSON_GetErrorPtr(), &line, &col);
        add_error(errors, "$", "JSON inválido perto da linha %d, coluna %d", line, col);
        free(text);
        return false;
    }
    free(text);

    if (!cJSON_IsObject(root)) {
        add_error(errors, "$", "esperado objeto na raiz, veio %s", json_type_name(root));
        cJSON_Delete(root);
        return false;
    }

    static const char *const keys[] = {"format", "version", "tick_rate", "window", "sprites",
                                       "entities", NULL};
    check_keys(root, "$", keys, errors);

    // "format" e "version" deixam claro o que o arquivo é, e permitem mudar o
    // formato no futuro sem quebrar cenas antigas em silêncio.
    char format[MAX_NAME];
    if (read_string(root, "format", "$", true, "", format, sizeof format, errors) &&
        strcmp(format, SCENE_FORMAT_NAME) != 0) {
        add_error(errors, "$.format", "esperado \"%s\", veio \"%s\"", SCENE_FORMAT_NAME, format);
    }
    int version;
    read_int_range(root, "version", "$", true, 0, SCENE_FORMAT_VERSION, SCENE_FORMAT_VERSION,
                   &version, errors);

    read_int_range(root, "tick_rate", "$", false, 60, 1, 1000, &out->tick_rate, errors);
    parse_window(root, out, errors);
    parse_sprites(root, file_path, out, errors);  // antes das entidades, que se referem a eles
    parse_entities(root, out, errors);

    cJSON_Delete(root);
    return errors->count == 0;
}

// Escreve texto como string JSON (com aspas e escapes).
static void print_json_string(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { fputc('\\', f); fputc(c, f); }
        else if (c == '\n') fputs("\\n", f);
        else if (c < 0x20) fprintf(f, "\\u%04x", c);
        else fputc(c, f);
    }
    fputc('"', f);
}

void scene_print_errors(const char *file_path, const SceneErrors *errors) {
    for (int i = 0; i < errors->count; i++) {
        fputs("{\"error\":\"scene\",\"file\":", stderr);
        print_json_string(stderr, file_path);
        fputs(",\"path\":", stderr);
        print_json_string(stderr, errors->items[i].path);
        fputs(",\"message\":", stderr);
        print_json_string(stderr, errors->items[i].message);
        fputs("}\n", stderr);
    }
    if (errors->count >= MAX_ERRORS) {
        fprintf(stderr, "{\"error\":\"scene\",\"message\":\"mais erros omitidos (limite %d)\"}\n",
                MAX_ERRORS);
    }
}

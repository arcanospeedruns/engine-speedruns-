// scene.c — lê o JSON da cena, valida e preenche a struct Scene.
//
// As regras gerais (campo desconhecido, chave repetida, tipo e faixa de
// cada valor) ficam em json_check.c, que o replay também usa. Aqui ficam
// só as partes da cena: quais campos existem, suas faixas, e as
// referências entre eles (entidade -> sprite, id único).
// Os erros são acumulados: a gente mostra todos de uma vez, não só o
// primeiro, para que a correção aconteça numa rodada só.
#include "scene.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "json_check.h"

// ---------------------------------------------------------------------------
// Leitores que convertem para os tipos da cena (int, float, cor)
// ---------------------------------------------------------------------------

static void read_int(const cJSON *obj, const char *key, const char *path, bool required,
                     int fallback, int min, int max, int *out, JsonErrors *e) {
    long long v;
    jc_read_int_range(obj, key, path, required, fallback, min, max, &v, e);
    *out = (int)v;  // jc_read_int_range garante que cabe (ou devolve o padrão)
}

static bool read_float(const cJSON *obj, const char *key, const char *path, bool required,
                       float fallback, double min, double max, float *out, JsonErrors *e) {
    double v;
    bool ok = jc_read_number(obj, key, path, required, fallback, min, max, &v, e);
    *out = (float)v;
    return ok;
}

// Par de números, como posição [x, y]. Valores limitados a ±1e7 pixels.
static void read_pair(const cJSON *obj, const char *key, const char *path, bool required,
                      const char *shape, float *a, float *b, JsonErrors *e) {
    static const double zero2[2] = {0, 0};
    double v[2];
    jc_read_numbers(obj, key, path, required, 2, zero2, 1e7, v, shape, e);
    *a = (float)v[0];
    *b = (float)v[1];
}

static void read_color(const cJSON *obj, const char *key, const char *path,
                       SceneColor fallback, SceneColor *out, JsonErrors *e) {
    unsigned char c[4] = {fallback.r, fallback.g, fallback.b, fallback.a};
    jc_read_color(obj, key, path, c, e);
    *out = (SceneColor){c[0], c[1], c[2], c[3]};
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
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(root, "window");
    if (w == NULL) {
        jc_error(e, path, "missing_field", "campo obrigatório ausente; esperado objeto");
        return;
    }
    if (!cJSON_IsObject(w)) {
        jc_error(e, path, "wrong_type", "esperado objeto, veio %s", jc_type_name(w));
        return;
    }
    static const char *const keys[] = {"width", "height", "title", "background", NULL};
    jc_check_keys(w, path, keys, e);
    read_int(w, "width", path, true, 800, 64, 8192, &s->width, e);
    read_int(w, "height", path, true, 450, 64, 8192, &s->height, e);
    jc_read_string(w, "title", path, false, "engine", s->title, sizeof s->title, e);
    read_color(w, "background", path, (SceneColor){0, 0, 0, 255}, &s->background, e);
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

static int find_sprite(const Scene *s, const char *name) {
    for (int i = 0; i < s->sprite_count; i++) {
        if (strcmp(s->sprites[i].name, name) == 0) return i;
    }
    return -1;
}

static void parse_entity(const cJSON *obj, const char *path, Scene *s, Entity *ent,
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
    if (jc_read_string(obj, "sprite", path, true, "", sprite_name, sizeof sprite_name, e)) {
        ent->sprite = find_sprite(s, sprite_name);
        if (ent->sprite < 0) {
            jc_child_path(p, sizeof p, path, "sprite");
            jc_error(e, p, "unknown_reference", "sprite \"%s\" não foi declarado em $.sprites",
                     sprite_name);
        }
    }

    read_pair(obj, "position", path, true, "[x, y]", &ent->x, &ent->y, e);
    read_pair(obj, "velocity", path, false, "[vx, vy]", &ent->vx, &ent->vy, e);
    read_float(obj, "scale", path, false, 1.0f, 0.001, 1000.0, &ent->scale, e);
    read_float(obj, "rotation", path, false, 0.0f, -360000.0, 360000.0, &ent->rotation, e);
    read_color(obj, "tint", path, (SceneColor){255, 255, 255, 255}, &ent->tint, e);

    // "input": { "speed": 200 } — liga o controle pelo teclado (setas ou WASD).
    const cJSON *input = cJSON_GetObjectItemCaseSensitive(obj, "input");
    ent->has_input = false;
    if (input != NULL) {
        jc_child_path(p, sizeof p, path, "input");
        if (!cJSON_IsObject(input)) {
            jc_error(e, p, "wrong_type", "esperado objeto { \"speed\": número }, veio %s",
                     jc_type_name(input));
        } else {
            static const char *const input_keys[] = {"speed", NULL};
            jc_check_keys(input, p, input_keys, e);
            ent->has_input = read_float(input, "speed", p, true, 0, 0.0, 1e6, &ent->input_speed, e);
        }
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
        jc_index_path(p, sizeof p, path, i);
        if (s->entity_count >= MAX_ENTITIES) {
            jc_error(e, p, "too_many", "entidades demais (máximo %d)", MAX_ENTITIES);
            return;
        }
        if (!cJSON_IsObject(item)) {
            jc_error(e, p, "wrong_type", "esperado objeto, veio %s", jc_type_name(item));
        } else {
            Entity *ent = &s->entities[s->entity_count];
            memset(ent, 0, sizeof *ent);
            parse_entity(item, p, s, ent, e);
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

    static const char *const keys[] = {"format", "version", "tick_rate", "window", "sprites",
                                       "entities", NULL};
    jc_check_keys(root, "$", keys, errors);

    // "format" e "version" deixam claro o que o arquivo é, e permitem mudar o
    // formato no futuro sem quebrar cenas antigas em silêncio.
    char format[MAX_NAME];
    if (jc_read_string(root, "format", "$", true, "", format, sizeof format, errors) &&
        strcmp(format, SCENE_FORMAT_NAME) != 0) {
        jc_error(errors, "$.format", "invalid_value", "esperado \"%s\", veio \"%s\"",
                 SCENE_FORMAT_NAME, format);
    }
    int version;
    read_int(root, "version", "$", true, 0, SCENE_FORMAT_VERSION, SCENE_FORMAT_VERSION,
             &version, errors);

    read_int(root, "tick_rate", "$", false, 60, 1, 1000, &out->tick_rate, errors);
    parse_window(root, out, errors);
    parse_sprites(root, file_path, out, errors);  // antes das entidades, que se referem a eles
    parse_entities(root, out, errors);

    cJSON_Delete(root);
    return errors->count == 0;
}

// scene_internal.h — funções compartilhadas entre scene.c (partes comuns e
// versão 1) e scene_v2.c (versão 2). Não faz parte da interface pública.
#ifndef SCENE_INTERNAL_H
#define SCENE_INTERNAL_H

#include "cJSON.h"
#include "json_check.h"
#include "scene.h"

// Leitores que convertem para os tipos da cena (int, float, par, cor).
// Mesma regra dos jc_read_*: só escrevem em `out` o valor lido ou o padrão.
void sc_read_int(const cJSON *obj, const char *key, const char *path, bool required,
                 int fallback, int min, int max, int *out, JsonErrors *e);
bool sc_read_float(const cJSON *obj, const char *key, const char *path, bool required,
                   float fallback, double min, double max, float *out, JsonErrors *e);
// Par de números, como posição [x, y]. Valores limitados a ±NUMBER_LIMIT.
bool sc_read_pair(const cJSON *obj, const char *key, const char *path, bool required,
                  const char *shape, float *a, float *b, JsonErrors *e);
void sc_read_color(const cJSON *obj, const char *key, const char *path, SceneColor fallback,
                   SceneColor *out, JsonErrors *e);

// Pega obj[key] e confere que é objeto. Devolve NULL se ausente (erro
// missing_field se `required`) ou de outro tipo (erro wrong_type).
// `hint` descreve o formato esperado na mensagem, ex.: "{ \"box\": [w, h] }".
const cJSON *sc_get_object(const cJSON *obj, const char *key, const char *path, bool required,
                           const char *hint, JsonErrors *e);

int sc_find_sprite(const Scene *s, const char *name);

// Lê as partes exclusivas da versão 2 (seed, actions, vars, prefabs,
// entities, rules). As partes comuns (window, sprites...) já foram lidas.
void sc_parse_v2(const cJSON *root, Scene *s, JsonErrors *e);

#endif

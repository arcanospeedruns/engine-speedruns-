// json_check.c — validação de JSON comum à cena e ao replay (ver json_check.h).
//
// Regras (pensadas para quem gera os arquivos automaticamente):
//   * Campo desconhecido é erro. Um erro de digitação ("positon") não pode
//     passar em silêncio.
//   * Chave repetida é erro (o JSON aceitaria, mas só a primeira valeria).
//   * Tipo errado é erro, com o tipo esperado na mensagem.
//   * Números infinitos, NaN ou fora da faixa são erro.
#include "json_check.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Registro de erros e caminhos
// ---------------------------------------------------------------------------

void jc_error(JsonErrors *e, const char *path, const char *code, const char *fmt, ...) {
    if (e->count >= MAX_ERRORS) { e->truncated = true; return; }
    JsonError *err = &e->items[e->count++];
    snprintf(err->path, sizeof err->path, "%s", path);
    snprintf(err->code, sizeof err->code, "%s", code);
    va_list args;
    va_start(args, fmt);
    vsnprintf(err->message, sizeof err->message, fmt, args);
    va_end(args);
}

void jc_child_path(char *out, size_t n, const char *parent, const char *key) {
    snprintf(out, n, "%s.%s", parent, key);
}

void jc_index_path(char *out, size_t n, const char *parent, int index) {
    snprintf(out, n, "%s[%d]", parent, index);
}

const char *jc_type_name(const cJSON *v) {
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
// Leitura do arquivo
// ---------------------------------------------------------------------------

// Lê tudo de `f` em blocos, aumentando o buffer com realloc conforme
// precisa. Não usa ftell para saber o tamanho antes: em pipes e na entrada
// padrão o ftell falha (devolve -1), e isso viraria um malloc errado.
// Devolve NULL se faltar memória ou houver erro de leitura.
static char *read_stream(FILE *f, size_t *out_len) {
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);
    if (buf == NULL) return NULL;
    for (;;) {
        if (len + 1 >= cap) {  // +1: sempre sobra lugar para o '\0'
            char *bigger = realloc(buf, cap * 2);
            if (bigger == NULL) { free(buf); return NULL; }
            buf = bigger;
            cap *= 2;
        }
        size_t got = fread(buf + len, 1, cap - len - 1, f);
        len += got;
        if (got == 0) break;
    }
    if (ferror(f)) { free(buf); return NULL; }
    buf[len] = '\0';
    *out_len = len;
    return buf;
}

// Linha e coluna de uma posição no texto, para erros de sintaxe.
static void line_col(const char *text, const char *at, int *line, int *col) {
    *line = 1; *col = 1;
    for (const char *c = text; c < at && *c; c++) {
        if (*c == '\n') { (*line)++; *col = 1; } else { (*col)++; }
    }
}

cJSON *jc_parse_file(const char *file_path, JsonErrors *e) {
    bool from_stdin = strcmp(file_path, "-") == 0;
    FILE *f = from_stdin ? stdin : fopen(file_path, "rb");
    if (f == NULL) {
        jc_error(e, "$", "file_not_found", "não foi possível abrir o arquivo %s", file_path);
        return NULL;
    }
    size_t len = 0;
    char *text = read_stream(f, &len);  // em diretórios a leitura falha aqui
    if (!from_stdin) fclose(f);
    if (text == NULL) {
        jc_error(e, "$", "file_read_failed", "não foi possível ler o arquivo %s", file_path);
        return NULL;
    }
    // Um byte zero no meio cortaria o texto em silêncio (o leitor de JSON
    // pararia ali e acharia que o arquivo acabou).
    if (strlen(text) != len) {
        int line, col;
        line_col(text, text + strlen(text), &line, &col);
        jc_error(e, "$", "invalid_json", "byte nulo no arquivo, linha %d, coluna %d", line, col);
        free(text);
        return NULL;
    }

    // require_null_terminated = 1: texto sobrando depois do JSON é erro.
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithOpts(text, &end, 1);
    if (root == NULL) {
        int line, col;
        line_col(text, end ? end : cJSON_GetErrorPtr(), &line, &col);
        jc_error(e, "$", "invalid_json", "JSON inválido perto da linha %d, coluna %d", line, col);
    }
    free(text);
    return root;
}

// ---------------------------------------------------------------------------
// Chaves de objeto
// ---------------------------------------------------------------------------

// Distância de edição entre duas palavras (quantas letras trocar, inserir
// ou apagar). Usada para sugerir "você quis dizer position?".
static int edit_distance(const char *a, const char *b) {
    int la = (int)strlen(a), lb = (int)strlen(b);
    if (la > 63 || lb > 63) return 99;
    int prev[64], cur[64];
    for (int j = 0; j <= lb; j++) prev[j] = j;
    for (int i = 1; i <= la; i++) {
        cur[0] = i;
        for (int j = 1; j <= lb; j++) {
            int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            int best = prev[j - 1] + cost;
            if (prev[j] + 1 < best) best = prev[j] + 1;
            if (cur[j - 1] + 1 < best) best = cur[j - 1] + 1;
            cur[j] = best;
        }
        memcpy(prev, cur, sizeof(int) * (size_t)(lb + 1));
    }
    return prev[lb];
}

// O JSON permite a mesma chave duas vezes no objeto, mas o leitor só
// enxerga a primeira. Isso é armadilha: quem "corrige" um campo
// acrescentando de novo no fim nunca vê a correção valer. Então é erro.
void jc_check_duplicates(const cJSON *obj, const char *path, JsonErrors *e) {
    const cJSON *item;
    cJSON_ArrayForEach(item, obj) {
        for (const cJSON *prev = obj->child; prev != item; prev = prev->next) {
            if (strcmp(prev->string, item->string) == 0) {
                char p[MAX_ERROR_TEXT];
                jc_child_path(p, sizeof p, path, item->string);
                jc_error(e, p, "duplicate_key",
                         "campo repetido no mesmo objeto; deixe só uma ocorrência");
                break;
            }
        }
    }
}

const char *jc_closest(const char *word, const char *const *names, int n) {
    const char *best = NULL;
    int best_d = 3;
    for (int i = 0; i < n; i++) {
        int d = edit_distance(word, names[i]);
        if (d < best_d) { best_d = d; best = names[i]; }
    }
    return best;
}

void jc_join(char *out, size_t size, const char *const *names, int n) {
    out[0] = '\0';
    for (int i = 0; i < n; i++) {
        // Se não cabe o próximo nome (mais ", ..."), termina com "..." em
        // vez de cortar um nome no meio.
        if (strlen(out) + strlen(names[i]) + 7 >= size) {
            strncat(out, ", ...", size - strlen(out) - 1);
            return;
        }
        strncat(out, i ? ", " : "", size - strlen(out) - 1);
        strncat(out, names[i], size - strlen(out) - 1);
    }
}

void jc_unknown_reference(JsonErrors *e, const char *path, const char *what, const char *name,
                          const char *where, const char *const *names, int n) {
    char list[MAX_ERROR_MESSAGE / 2];
    jc_join(list, sizeof list, names, n);
    const char *best = jc_closest(name, names, n);
    if (n == 0) {
        jc_error(e, path, "unknown_reference", "%s \"%s\" não existe (%s); não há nenhum declarado",
                 what, name, where);
    } else if (best != NULL) {
        jc_error(e, path, "unknown_reference",
                 "%s \"%s\" não existe (%s); você quis dizer \"%s\"? Opções: %s", what, name, where,
                 best, list);
    } else {
        jc_error(e, path, "unknown_reference", "%s \"%s\" não existe (%s); opções: %s", what, name,
                 where, list);
    }
}

const char *jc_find_hint(const JcHint *hints, const char *field) {
    for (int i = 0; hints != NULL && hints[i].field != NULL; i++) {
        if (strcmp(hints[i].field, field) == 0) return hints[i].hint;
    }
    return NULL;
}

void jc_check_keys(const cJSON *obj, const char *path, const char *const *allowed,
                   JsonErrors *e) {
    jc_check_keys_hint(obj, path, allowed, NULL, e);
}

void jc_check_keys_hint(const cJSON *obj, const char *path, const char *const *allowed,
                        const JcHint *hints, JsonErrors *e) {
    jc_check_duplicates(obj, path, e);
    int n = 0;
    while (allowed[n] != NULL) n++;
    const cJSON *item;
    cJSON_ArrayForEach(item, obj) {
        bool ok = false;
        for (int i = 0; i < n; i++) {
            if (strcmp(item->string, allowed[i]) == 0) { ok = true; break; }
        }
        if (ok) continue;

        char p[MAX_ERROR_TEXT];
        jc_child_path(p, sizeof p, path, item->string);
        char list[MAX_ERROR_MESSAGE / 2];
        jc_join(list, sizeof list, allowed, n);
        // Dica para campos inventados comuns; senão, o campo aceito mais
        // parecido, se for bem parecido.
        const char *hint = jc_find_hint(hints, item->string);
        const char *best = jc_closest(item->string, allowed, n);
        if (hint != NULL) {
            jc_error(e, p, "unknown_field", "campo desconhecido; %s. Campos aceitos aqui: %s",
                     hint, list);
        } else if (best != NULL) {
            jc_error(e, p, "unknown_field",
                     "campo desconhecido; você quis dizer \"%s\"? Campos aceitos aqui: %s", best, list);
        } else {
            jc_error(e, p, "unknown_field", "campo desconhecido; campos aceitos aqui: %s", list);
        }
    }
}

// ---------------------------------------------------------------------------
// Leitores de campo
// ---------------------------------------------------------------------------

bool jc_read_number(const cJSON *obj, const char *key, const char *path, bool required,
                    double fallback, double min, double max, double *out, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    *out = fallback;
    if (v == NULL) {
        if (required) jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado um número");
        return !required;
    }
    if (!cJSON_IsNumber(v)) {
        jc_error(e, p, "wrong_type", "esperado número, veio %s", jc_type_name(v));
        return false;
    }
    double d = v->valuedouble;
    if (!isfinite(d) || d < min || d > max) {
        jc_error(e, p, "out_of_range", "valor %g fora do intervalo [%g, %g]", d, min, max);
        return false;
    }
    *out = d;
    return true;
}

bool jc_read_int_range(const cJSON *obj, const char *key, const char *path, bool required,
                       long long fallback, long long min, long long max, long long *out,
                       JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    *out = fallback;
    if (v == NULL) {
        if (required)
            jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado inteiro entre %lld e %lld",
                     min, max);
        return !required;
    }
    if (!cJSON_IsNumber(v)) {
        jc_error(e, p, "wrong_type", "esperado inteiro, veio %s", jc_type_name(v));
        return false;
    }
    double d = v->valuedouble;
    // Confere o intervalo ainda em double: converter 1e20 para inteiro seria
    // comportamento indefinido em C.
    if (!isfinite(d) || d < (double)min || d > (double)max) {
        jc_error(e, p, "out_of_range", "valor %g fora do intervalo [%lld, %lld]", d, min, max);
        return false;
    }
    if (d != floor(d)) {
        jc_error(e, p, "not_integer", "esperado inteiro, veio %g (tem parte decimal)", d);
        return false;
    }
    *out = (long long)d;
    return true;
}

bool jc_read_string(const cJSON *obj, const char *key, const char *path, bool required,
                    const char *fallback, char *out, size_t out_size, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    snprintf(out, out_size, "%s", fallback);
    if (v == NULL) {
        if (required) jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado texto");
        return !required;
    }
    if (!cJSON_IsString(v)) {
        jc_error(e, p, "wrong_type", "esperado texto, veio %s", jc_type_name(v));
        return false;
    }
    if (strlen(v->valuestring) >= out_size) {
        jc_error(e, p, "too_long", "texto longo demais (máximo %d caracteres)", (int)out_size - 1);
        return false;
    }
    snprintf(out, out_size, "%s", v->valuestring);
    return true;
}

bool jc_read_bool(const cJSON *obj, const char *key, const char *path, bool required,
                  bool fallback, bool *out, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    *out = fallback;
    if (v == NULL) {
        if (required) jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado true ou false");
        return !required;
    }
    if (!cJSON_IsBool(v)) {
        jc_error(e, p, "wrong_type", "esperado true ou false, veio %s", jc_type_name(v));
        return false;
    }
    *out = cJSON_IsTrue(v);
    return true;
}

bool jc_read_numbers(const cJSON *obj, const char *key, const char *path, bool required,
                     int n, const double *fallback, double limit, double *out,
                     const char *shape, JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    for (int i = 0; i < n; i++) out[i] = fallback[i];
    if (v == NULL) {
        if (required) jc_error(e, p, "missing_field", "campo obrigatório ausente; esperado %s", shape);
        return !required;
    }
    if (!cJSON_IsArray(v)) {
        jc_error(e, p, "wrong_type", "esperado %s, veio %s", shape, jc_type_name(v));
        return false;
    }
    if (cJSON_GetArraySize(v) != n) {
        jc_error(e, p, "wrong_type", "esperado %s, veio array com %d itens", shape,
                 cJSON_GetArraySize(v));
        return false;
    }
    for (int i = 0; i < n; i++) {
        const cJSON *item = cJSON_GetArrayItem(v, i);
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, p, i);
        if (!cJSON_IsNumber(item)) {
            jc_error(e, ip, "wrong_type", "esperado número, veio %s", jc_type_name(item));
            return false;
        }
        if (!isfinite(item->valuedouble) || fabs(item->valuedouble) > limit) {
            jc_error(e, ip, "out_of_range", "valor %g fora do intervalo [%g, %g]",
                     item->valuedouble, -limit, limit);
            return false;
        }
        out[i] = item->valuedouble;
    }
    return true;
}

bool jc_read_color(const cJSON *obj, const char *key, const char *path, unsigned char rgba[4],
                   JsonErrors *e) {
    char p[MAX_ERROR_TEXT];
    jc_child_path(p, sizeof p, path, key);
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (v == NULL) return true;  // cor é sempre opcional; fica o padrão
    int size = cJSON_IsArray(v) ? cJSON_GetArraySize(v) : -1;
    if (size != 3 && size != 4) {
        jc_error(e, p, "wrong_type",
                 "esperado [r, g, b] ou [r, g, b, a] com inteiros de 0 a 255, veio %s",
                 cJSON_IsArray(v) ? "array com outro número de itens" : jc_type_name(v));
        return false;
    }
    unsigned char c[4] = {0, 0, 0, 255};
    for (int i = 0; i < size; i++) {
        const cJSON *item = cJSON_GetArrayItem(v, i);
        char ip[MAX_ERROR_TEXT];
        jc_index_path(ip, sizeof ip, p, i);
        if (!cJSON_IsNumber(item)) {
            jc_error(e, ip, "wrong_type", "esperado inteiro de 0 a 255, veio %s", jc_type_name(item));
            return false;
        }
        double d = item->valuedouble;
        if (!isfinite(d) || d < 0 || d > 255) {
            jc_error(e, ip, "out_of_range", "esperado inteiro de 0 a 255, veio %g", d);
            return false;
        }
        if (d != floor(d)) {
            jc_error(e, ip, "not_integer", "esperado inteiro de 0 a 255, veio %g", d);
            return false;
        }
        c[i] = (unsigned char)d;
    }
    memcpy(rgba, c, 4);
    return true;
}

// ---------------------------------------------------------------------------
// Saída
// ---------------------------------------------------------------------------

void json_write_string(FILE *f, const char *s) {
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

void jc_print_errors(const char *file_path, const JsonErrors *e) {
    fputs("{\"ok\":false,\"file\":", stdout);
    json_write_string(stdout, file_path);
    fputs(",\"errors\":[", stdout);
    for (int i = 0; i < e->count; i++) {
        fputs(i ? ",\n  {\"path\":" : "\n  {\"path\":", stdout);
        json_write_string(stdout, e->items[i].path);
        fputs(",\"code\":", stdout);
        json_write_string(stdout, e->items[i].code);
        fputs(",\"message\":", stdout);
        json_write_string(stdout, e->items[i].message);
        fputs("}", stdout);
    }
    fprintf(stdout, "\n],\"truncated\":%s}\n", e->truncated ? "true" : "false");
}

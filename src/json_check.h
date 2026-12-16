// json_check.h — validação de arquivos JSON, comum à cena e ao replay.
//
// Todo arquivo que a engine lê (cena, entradas gravadas) passa pelas mesmas
// regras e devolve erros no mesmo formato. Cada erro tem:
//   * path:    onde está o problema, ex.: "$.entities[0].position"
//   * code:    o tipo do problema, um identificador fixo em inglês
//              (ex.: "unknown_field"). Programas devem decidir pelo code,
//              que não muda; a mensagem é para leitura e pode mudar.
//   * message: explicação em português, com o valor esperado.
// A lista completa de codes está em docs/formato-cena.md.
//
// Os leitores de campo (jc_read_*) conferem tipo e faixa, registram o erro
// se não bater e devolvem false. Os erros se acumulam: quem chama continua
// lendo o resto do arquivo, para mostrar todos os problemas de uma vez.
#ifndef JSON_CHECK_H
#define JSON_CHECK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "cJSON.h"

#define MAX_ERRORS 32
#define MAX_ERROR_TEXT 256
#define MAX_ERROR_CODE 32
#define MAX_ERROR_MESSAGE 512

typedef struct {
    char path[MAX_ERROR_TEXT];
    char code[MAX_ERROR_CODE];
    char message[MAX_ERROR_MESSAGE];
} JsonError;

typedef struct {
    int count;
    bool truncated;            // true se houve mais erros do que cabem na lista
    JsonError items[MAX_ERRORS];
} JsonErrors;

// Registra um erro. `fmt` funciona como no printf.
void jc_error(JsonErrors *e, const char *path, const char *code, const char *fmt, ...);

// Caminhos: "$.window" + "width" -> "$.window.width"; "$.entities" + 2 -> "$.entities[2]".
void jc_child_path(char *out, size_t n, const char *parent, const char *key);
void jc_index_path(char *out, size_t n, const char *parent, int index);

// Nome do tipo JSON em português ("objeto", "número", ...), para mensagens.
const char *jc_type_name(const cJSON *v);

// Lê o arquivo inteiro e interpreta como JSON. "-" lê da entrada padrão.
// Exige que o texto termine junto com o JSON (lixo depois é erro).
// Em caso de falha devolve NULL e registra o erro (file_not_found,
// file_read_failed ou invalid_json, este com linha e coluna).
cJSON *jc_parse_file(const char *file_path, JsonErrors *e);

// Erro se o objeto tiver a mesma chave duas vezes (duplicate_key).
void jc_check_duplicates(const cJSON *obj, const char *path, JsonErrors *e);

// Erro se o objeto tiver chave repetida ou fora da lista `allowed`
// (terminada em NULL). Sugere a chave aceita mais parecida.
void jc_check_keys(const cJSON *obj, const char *path, const char *const *allowed, JsonErrors *e);

// Dica para um campo que não existe mas que costuma ser tentado (ex.:
// "follow" numa entidade), apontando o recurso certo.
typedef struct {
    const char *field;
    const char *hint;
} JcHint;

// Igual a jc_check_keys, mas se o campo desconhecido está em `hints`
// (terminada em {NULL, NULL}), a mensagem traz a dica dele.
void jc_check_keys_hint(const cJSON *obj, const char *path, const char *const *allowed,
                        const JcHint *hints, JsonErrors *e);

// Dica de `hints` para `field`, ou NULL.
const char *jc_find_hint(const JcHint *hints, const char *field);

// Nome de `names` (n itens) mais parecido com `word`, ou NULL se nenhum é
// parecido o bastante (até 2 letras de diferença).
const char *jc_closest(const char *word, const char *const *names, int n);

// Junta `names` em "a, b, c" (cortado se não couber em `size`).
void jc_join(char *out, size_t size, const char *const *names, int n);

// Erro unknown_reference padronizado, com sugestão e lista de opções:
//   tag "bal" não existe (declarada em tags de entidades/prefabs); você quis dizer "ball"? Opções: ball, paddle
// `what` diz o tipo da coisa ("tag", "variável"...) e `where` onde ela se declara.
void jc_unknown_reference(JsonErrors *e, const char *path, const char *what, const char *name,
                          const char *where, const char *const *names, int n);

// Leitores de campo. `required` diz se a ausência é erro (missing_field)
// ou se vale o `fallback`. Devolvem true se o valor em `out` é válido.

// Número em [min, max]. Rejeita infinito e NaN.
bool jc_read_number(const cJSON *obj, const char *key, const char *path, bool required,
                    double fallback, double min, double max, double *out, JsonErrors *e);

// Inteiro em [min, max] (sem parte decimal).
bool jc_read_int_range(const cJSON *obj, const char *key, const char *path, bool required,
                       long long fallback, long long min, long long max, long long *out,
                       JsonErrors *e);

// Texto que cabe em `out_size` bytes (contando o '\0').
bool jc_read_string(const cJSON *obj, const char *key, const char *path, bool required,
                    const char *fallback, char *out, size_t out_size, JsonErrors *e);

// Booleano (true/false).
bool jc_read_bool(const cJSON *obj, const char *key, const char *path, bool required,
                  bool fallback, bool *out, JsonErrors *e);

// Array de exatamente `n` números em [-limit, limit]. `shape` descreve o
// formato na mensagem de erro, ex.: "[x, y]".
bool jc_read_numbers(const cJSON *obj, const char *key, const char *path, bool required,
                     int n, const double *fallback, double limit, double *out,
                     const char *shape, JsonErrors *e);

// Cor opcional: [r, g, b] ou [r, g, b, a], inteiros de 0 a 255.
// `rgba` entra com o valor padrão e sai com a cor lida.
bool jc_read_color(const cJSON *obj, const char *key, const char *path, unsigned char rgba[4],
                   JsonErrors *e);

// Escreve `s` como string JSON (com aspas e escapes) em `f`.
void json_write_string(FILE *f, const char *s);

// Imprime a falha como UM documento JSON em stdout:
//   {"ok":false,"file":"...","errors":[{"path":"...","code":"...","message":"..."}],"truncated":false}
void jc_print_errors(const char *file_path, const JsonErrors *e);

#endif

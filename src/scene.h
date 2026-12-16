// scene.h — formato da cena e o carregador.
//
// A cena é um arquivo JSON (descrito em docs/formato-cena.md). Este módulo
// lê o arquivo, confere cada campo e preenche as structs abaixo. Se algo
// estiver errado, ele NÃO adivinha: junta todos os erros, cada um com o
// caminho exato do campo (ex.: "$.entities[0].position"), para que quem
// escreveu a cena (pessoa ou IA) saiba exatamente o que corrigir.
#ifndef SCENE_H
#define SCENE_H

#include <stdbool.h>

#define SCENE_FORMAT_NAME "engine-scene"
#define SCENE_FORMAT_VERSION 1

#define MAX_SPRITES 64
#define MAX_ENTITIES 256
#define MAX_NAME 64
#define MAX_PATH_LEN 256
#define MAX_TITLE 128
#define MAX_ERRORS 32
#define MAX_ERROR_TEXT 256

typedef struct {
    unsigned char r, g, b, a;
} SceneColor;

// Uma imagem declarada em "sprites": um nome e o caminho do arquivo.
typedef struct {
    char name[MAX_NAME];
    char path[MAX_PATH_LEN];   // já resolvido em relação à pasta da cena
} SpriteDef;

// Uma entidade: algo que existe na cena e é desenhado.
typedef struct {
    char id[MAX_NAME];
    int sprite;                // índice em Scene.sprites
    float x, y;                // posição do centro, em pixels
    float vx, vy;              // velocidade constante, em pixels por segundo
    float scale;               // 1 = tamanho original da imagem
    float rotation;            // graus, sentido horário
    SceneColor tint;           // cor multiplicada na imagem (branco = sem mudança)
    bool has_input;            // true se o teclado controla esta entidade
    float input_speed;         // pixels por segundo quando uma seta está apertada
} Entity;

typedef struct {
    int width, height;
    char title[MAX_TITLE];
    SceneColor background;
    int tick_rate;             // passos de simulação por segundo (tempo fixo)

    int sprite_count;
    SpriteDef sprites[MAX_SPRITES];

    int entity_count;
    Entity entities[MAX_ENTITIES];
} Scene;

// Um erro de validação: onde (caminho JSON) e o quê.
typedef struct {
    char path[MAX_ERROR_TEXT];
    char message[MAX_ERROR_TEXT];
} SceneError;

typedef struct {
    int count;
    bool truncated;            // true se houve mais erros do que cabem na lista
    SceneError items[MAX_ERRORS];
} SceneErrors;

// Lê e valida o arquivo. Devolve true se a cena está correta.
// Em caso de falha, `errors` tem a lista de problemas encontrados.
bool scene_load(const char *file_path, Scene *out, SceneErrors *errors);

// Imprime o resultado da validação como UM documento JSON em stdout:
//   {"ok":false,"file":"...","errors":[{"path":"...","message":"..."}, ...]}
// Fácil de ler por pessoas e de interpretar por programas.
void scene_print_errors(const char *file_path, const SceneErrors *errors);

// Escreve `s` como string JSON (com aspas e escapes) em `f`.
#include <stdio.h>
void json_write_string(FILE *f, const char *s);

#endif

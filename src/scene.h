// scene.h — formato da cena e o carregador.
//
// A cena é um arquivo JSON (descrito em docs/formato-cena.md). Este módulo
// lê o arquivo, confere cada campo e preenche as structs abaixo. Se algo
// estiver errado, ele NÃO adivinha: junta todos os erros, cada um com o
// caminho exato do campo (ex.: "$.entities[0].position"), para que quem
// escreveu a cena (pessoa ou IA) saiba exatamente o que corrigir.
//
// Há duas versões do formato. As duas são lidas para as MESMAS structs:
// a versão 1 é convertida na hora da leitura para o modelo da versão 2
// (scene.c), e daí em diante a engine só conhece um modelo. A versão 2
// é lida em scene_v2.c.
#ifndef SCENE_H
#define SCENE_H

#include <stdbool.h>
#include <stdint.h>

#include "json_check.h"

#define SCENE_FORMAT_NAME "engine-scene"
#define SCENE_VERSION_MIN 1
#define SCENE_VERSION_MAX 2

#define MAX_SPRITES 64
#define MAX_SCENE_ENTITIES 256     // entidades declaradas em "entities"
#define MAX_PREFABS 64
#define MAX_ACTIONS 32             // cabe num uint32_t (um bit por ação)
#define MAX_KEYS_PER_ACTION 8
#define MAX_VARS 64
#define MAX_TAGS 32                // cabe num uint32_t (um bit por tag)
#define MAX_BEHAVIORS 4
#define MAX_RULES 128
#define MAX_CONDITIONS 8
#define MAX_RULE_ACTIONS 16
#define MAX_NAME 64
#define MAX_PATH_LEN 256
#define MAX_TITLE 128
#define MAX_TEXT 128

// Limite de valores numéricos em geral (posição, velocidade, variáveis).
#define NUMBER_LIMIT 1e7
#define VAR_LIMIT 1e15

typedef struct {
    unsigned char r, g, b, a;
} SceneColor;

// Uma imagem declarada em "sprites": um nome e o caminho do arquivo.
typedef struct {
    char name[MAX_NAME];
    char path[MAX_PATH_LEN];   // já resolvido em relação à pasta da cena
} SpriteDef;

// Uma ação nomeada ("p1_up") e as teclas que a acionam (qualquer uma serve).
typedef struct {
    char name[MAX_NAME];
    int key_count;
    int keys[MAX_KEYS_PER_ACTION];   // códigos de tecla da raylib
} ActionDef;

// Variável global do jogo e seu valor inicial.
typedef struct {
    char name[MAX_NAME];
    double initial;
} VarDef;

// Bordas da janela, como bits (para combinar várias).
enum { SIDE_LEFT = 1, SIDE_RIGHT = 2, SIDE_TOP = 4, SIDE_BOTTOM = 8, SIDE_ANY = 15 };

typedef enum {
    BEHAVIOR_AXIS_MOVE,         // teclas definem a velocidade
    BEHAVIOR_BOUNCE_WINDOW,     // quica nas bordas
    BEHAVIOR_WRAP_WINDOW,       // sai de um lado, entra do outro
    BEHAVIOR_DESTROY_OFFSCREEN, // some ao sair da janela
    BEHAVIOR_V1_INPUT           // "input" da versão 1 (só cenas v1)
} BehaviorKind;

typedef struct {
    BehaviorKind kind;
    int up, down, left, right; // axis_move: índice em Scene.actions, -1 = não usa
    float speed;               // axis_move e v1_input, pixels por segundo
    bool clamp;                // axis_move: não deixa sair da janela
    unsigned sides;            // bounce_window: bordas (bits SIDE_*)
} Behavior;

typedef enum { SHAPE_NONE, SHAPE_RECT, SHAPE_CIRCLE } ShapeKind;

// Uma entidade: algo que existe na cena. Todos os componentes são
// opcionais; os has_* dizem quais existem. A mesma struct serve para
// entidade da cena, prefab e entidade viva durante o jogo (world.c).
typedef struct {
    char id[MAX_NAME];
    char prefab[MAX_NAME];     // de qual prefab veio ("" = nenhum)
    float x, y;                // posição do centro, em pixels
    float vx, vy;              // velocidade, em pixels por segundo
    int layer;                 // ordem de desenho: menor primeiro
    uint32_t tags;             // bit i ligado = tem Scene.tags[i]

    ShapeKind shape;
    float shape_w, shape_h;    // retângulo: largura e altura
    float radius;              // círculo
    SceneColor shape_color;

    bool has_sprite;
    int sprite;                // índice em Scene.sprites
    float scale;               // 1 = tamanho original da imagem
    float rotation;            // graus, sentido horário
    SceneColor tint;           // cor multiplicada na imagem (branco = sem mudança)

    bool has_text;
    char text[MAX_TEXT];       // modelo, com {var} ainda sem substituir
    int text_size;
    SceneColor text_color;

    bool has_collider;
    float box_w, box_h;        // caixa de colisão (AABB) centrada na posição

    int behavior_count;
    Behavior behaviors[MAX_BEHAVIORS];

    // Estado de execução (usado só em world.c).
    bool dead;                 // marcada para sumir no fim do passo
    unsigned outside;          // bordas (SIDE_*) pelas quais está totalmente fora
    unsigned just_left;        // bordas pelas quais saiu NESTE passo
} Entity;

typedef struct {
    char name[MAX_NAME];
    Entity entity;             // id e posição não são usados
} PrefabDef;

// --- Regras: quando <evento>, se <condições>, faça <ações> ---

typedef enum {
    EVENT_COLLISION,
    EVENT_EXITS_WINDOW,
    EVENT_ACTION_PRESSED,
    EVENT_EVERY_TICKS,
    EVENT_START
} EventKind;

typedef struct {
    EventKind kind;
    int tag_a, tag_b;          // collision
    int tag;                   // exits_window
    unsigned sides;            // exits_window (bits SIDE_*)
    int action;                // action_pressed
    int every;                 // every_ticks
} RuleEvent;

typedef enum { CMP_EQ, CMP_NE, CMP_LT, CMP_LTE, CMP_GT, CMP_GTE } CompareOp;

typedef struct {
    int var;
    CompareOp op;
    double value;
} Condition;

// Quem a ação afeta: as entidades do evento ("a", "b", "self") ou um id.
typedef enum { TARGET_A, TARGET_B, TARGET_SELF, TARGET_ID } TargetKind;

typedef struct {
    TargetKind kind;
    char id[MAX_NAME];         // só para TARGET_ID
} Target;

typedef enum {
    DO_ADD_VAR, DO_SET_VAR, DO_DESTROY, DO_SPAWN, DO_SET_POSITION,
    DO_SET_VELOCITY, DO_REFLECT, DO_RANDOM_VELOCITY, DO_RESTART
} DoKind;

typedef struct {
    DoKind kind;
    int var;                   // add_var, set_var
    double value;              // add_var, set_var
    Target target;             // destroy, set_*, reflect, random_velocity, spawn com "at"
    int prefab;                // spawn: índice em Scene.prefabs
    bool has_at;               // spawn: true = "at" (alvo), false = "position"
    float x, y;                // spawn "position", set_position, set_velocity
    float offset_x, offset_y;  // spawn: somado à posição
    bool has_velocity;         // spawn: sobrescreve a velocidade do prefab
    float vx, vy;              // spawn
    bool has_random;           // spawn "random_offset"
    float range_x[2], range_y[2]; // random_velocity e spawn "random_offset"
    int axis;                  // reflect: 0 = x, 1 = y
} RuleAction;

typedef struct {
    RuleEvent when;
    int condition_count;
    Condition conditions[MAX_CONDITIONS];
    int action_count;
    RuleAction actions[MAX_RULE_ACTIONS];
} Rule;

typedef struct {
    int version;               // 1 ou 2, como veio no arquivo
    int width, height;
    char title[MAX_TITLE];
    SceneColor background;
    int tick_rate;             // passos de simulação por segundo (tempo fixo)
    uint64_t seed;             // semente do gerador aleatório

    int sprite_count;
    SpriteDef sprites[MAX_SPRITES];

    int action_count;
    ActionDef actions[MAX_ACTIONS];

    int var_count;
    VarDef vars[MAX_VARS];

    int tag_count;
    char tags[MAX_TAGS][MAX_NAME];

    int prefab_count;
    PrefabDef prefabs[MAX_PREFABS];

    int entity_count;
    Entity entities[MAX_SCENE_ENTITIES];

    int rule_count;
    Rule rules[MAX_RULES];
} Scene;

// Lê e valida o arquivo ("-" lê da entrada padrão; nesse caso caminhos de
// imagem relativos valem a partir da pasta atual). Devolve true se a cena
// está correta. Em caso de falha, `errors` tem a lista de problemas, que
// jc_print_errors (json_check.h) imprime como JSON.
bool scene_load(const char *file_path, Scene *out, JsonErrors *errors);

// Índices por nome (-1 se não existe).
int scene_find_action(const Scene *s, const char *name);
int scene_find_var(const Scene *s, const char *name);

#endif

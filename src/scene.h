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
#define MAX_SCENE_ENTITIES 1024    // entidades iniciais, já contando as geradas por "grid"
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
#define MAX_STATES 32              // cabe num uint32_t (um bit por estado)
#define MAX_TIMERS 32              // nomes de timer diferentes na cena (um bit por nome)
#define MAX_ENTITY_TIMERS 4        // timers rodando ao mesmo tempo numa entidade
#define MAX_CHOICES 8              // opções de {"choice": [...]}
#define MAX_GRID 64                // colunas ou linhas de um "grid"
#define MAX_FREE_GRID 256          // colunas ou linhas de um "free_cell"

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
    uint32_t active_in;        // estados em que funciona (bit i = Scene.states[i]); 0 = todos
    int up, down, left, right; // axis_move: índice em Scene.actions, -1 = não usa
    float speed;               // axis_move e v1_input, pixels por segundo
    bool clamp;                // axis_move: não deixa sair da janela
    unsigned sides;            // bounce_window: bordas (bits SIDE_*)
} Behavior;

// Triângulo: isósceles, com a ponta para "frente" (para cima com rotação 0).
typedef enum { SHAPE_NONE, SHAPE_RECT, SHAPE_CIRCLE, SHAPE_TRIANGLE } ShapeKind;

// Timer rodando numa entidade: quando `left` chega a 0, dispara o evento
// {"timer": nome} com a entidade como "self".
typedef struct {
    int name;                  // índice em Scene.timers
    int left;                  // passos que faltam
} EntityTimer;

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

    float rotation;            // graus, sentido horário; 0 = "frente" para cima
    ShapeKind shape;
    float shape_w, shape_h;    // retângulo e triângulo: largura e altura
    float radius;              // círculo
    SceneColor shape_color;

    bool has_sprite;
    int sprite;                // índice em Scene.sprites
    float scale;               // 1 = tamanho original da imagem
    float sprite_rotation;     // graus, somados à rotação da entidade no desenho
    SceneColor tint;           // cor multiplicada na imagem (branco = sem mudança)

    bool has_text;
    char text[MAX_TEXT];       // modelo, com {var} ainda sem substituir
    int text_size;
    SceneColor text_color;

    bool has_collider;
    float box_w, box_h;        // caixa de colisão (AABB) centrada na posição
    bool solid;                // "solid": corpos (body) não atravessam

    bool has_body;             // física de plataforma: gravidade e sólidos
    float gravity;             // pixels por segundo², somada a vy a cada passo

    bool screen_space;         // HUD: posição na tela, não se move com a câmera
    bool has_attach;           // "attach_to": copia a posição de outra entidade
    char attach[MAX_NAME];     // id da entidade seguida
    float attach_dx, attach_dy;// "attach_offset"
    uint32_t frozen_in;        // estados em que fica parada (mas visível); 0 = nenhum

    int behavior_count;
    Behavior behaviors[MAX_BEHAVIORS];

    int lifetime;              // passos até ser destruída (0 = para sempre)
    bool visible;              // false = não é desenhada (ações hide/show)
    uint32_t active_in;        // estados em que existe no jogo; 0 = todos
    int timer_count;
    EntityTimer timers[MAX_ENTITY_TIMERS];

    // Estado de execução (usado só em world.c).
    bool dead;                 // marcada para sumir no fim do passo
    uint32_t timers_fired;     // timers que chegaram a 0 NESTE passo (bit = Scene.timers)
    unsigned outside;          // bordas (SIDE_*) pelas quais está totalmente fora
    unsigned just_left;        // bordas pelas quais saiu NESTE passo
    bool on_ground;            // body: apoiada em cima de um sólido neste passo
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
    EVENT_START,
    EVENT_TIMER,               // um timer da entidade chegou a 0
    EVENT_ENTERS_STATE,        // primeiro passo num estado
    EVENT_ACTION_HELD          // todo passo em que a ação está apertada
} EventKind;

typedef struct {
    EventKind kind;
    int tag_a, tag_b;          // collision
    int tag;                   // exits_window
    unsigned sides;            // exits_window (bits SIDE_*)
    int action;                // action_pressed, action_held
    int every;                 // every_ticks
    bool since_state;          // every_ticks: conta desde a entrada no estado atual
    int timer;                 // timer: índice em Scene.timers
    int state;                 // enters_state: índice em Scene.states
} RuleEvent;

// Quem a ação afeta: as entidades do evento ("a", "b", "self"), a última
// criada por spawn nesta regra ("spawned"), um id ou todas com uma tag.
typedef enum { TARGET_A, TARGET_B, TARGET_SELF, TARGET_SPAWNED, TARGET_ID, TARGET_TAG } TargetKind;

typedef struct {
    TargetKind kind;
    char id[MAX_NAME];         // só para TARGET_ID
    int tag;                   // só para TARGET_TAG
} Target;

typedef enum { CMP_EQ, CMP_NE, CMP_LT, CMP_LTE, CMP_GT, CMP_GTE } CompareOp;

// Um número de ação ou condição. Pode ser fixo (5) ou um objeto
// estruturado, calculado na hora em que a ação roda:
//   {"var": "x"}             valor da variável
//   {"count": "tag"}         quantas entidades vivas têm a tag
//   {"random": [min, max]}   real sorteado no intervalo
//   {"random_int": [a, b]}   inteiro sorteado de a até b (inclusive)
//   {"choice": [v1, v2...]}  um dos números, sorteado
//   {"prop": "y", "of": alvo} propriedade de uma entidade (x, y, vx, vy,
//                            rotation, on_ground)
// e em todos os objetos, opcionais, "mul" e "add": resultado = base * mul + add.
// Não há expressões em texto: só estas formas, conferidas antes de rodar.
typedef enum {
    VALUE_NUMBER, VALUE_VAR, VALUE_COUNT, VALUE_RANDOM, VALUE_RANDOM_INT, VALUE_CHOICE, VALUE_PROP
} ValueKind;

// Propriedades de entidade que um valor {"prop"} pode ler.
typedef enum { PROP_X, PROP_Y, PROP_VX, PROP_VY, PROP_ROTATION, PROP_ON_GROUND } PropKind;

typedef struct {
    ValueKind kind;
    int ref;                   // VAR: índice em Scene.vars; COUNT: índice em Scene.tags
    double a, b;               // NUMBER: a; RANDOM e RANDOM_INT: [a, b]
    double mul, add;
    int choice_count;
    double choices[MAX_CHOICES];
    int prop;                  // PROP: PropKind
    Target of;                 // PROP: de qual entidade (não pode ser {"tag"})
} Value;

// Condição: compara uma variável, uma contagem de tag ou uma propriedade
// de entidade com um valor; ou confere o estado atual, uma ação segurada
// ou se uma entidade está no chão.
typedef enum { COND_VAR, COND_COUNT, COND_STATE, COND_ACTION_HELD, COND_ON_GROUND, COND_PROP } CondKind;

typedef struct {
    CondKind kind;
    int ref;                   // VAR: variável; COUNT: tag; STATE: estado; ACTION_HELD: ação
    int prop;                  // PROP: PropKind
    Target target;             // ON_GROUND e PROP: a entidade
    CompareOp op;
    Value value;
} Condition;

typedef enum {
    DO_ADD_VAR, DO_SET_VAR, DO_DESTROY, DO_SPAWN, DO_SET_POSITION,
    DO_SET_VELOCITY, DO_REFLECT, DO_RANDOM_VELOCITY, DO_RESTART,
    DO_MOVE, DO_ADD_VELOCITY, DO_START_TIMER, DO_SET_STATE, DO_HIDE, DO_SHOW,
    DO_ROTATE, DO_SET_ROTATION, DO_ADD_VELOCITY_FORWARD
} DoKind;

// "free_cell": sorteia uma casa de grade que não está ocupada por
// entidades com as tags de "avoid_tag".
typedef struct {
    int cols, rows;
    float cell;                // tamanho da casa, em pixels
    float origin_x, origin_y;  // canto superior esquerdo da grade
    uint32_t avoid;            // tags (bits) que ocupam casas
} FreeCell;

// reflect: eixo x, eixo y, ou o de menor sobreposição na colisão.
enum { AXIS_X = 0, AXIS_Y = 1, AXIS_AUTO = 2 };

typedef struct {
    DoKind kind;
    int var;                   // add_var, set_var
    Value value;               // add_var, set_var; start_timer: passos
    Target target;             // destroy, set_*, move, reflect, hide, show, start_timer, spawn "at"
    int prefab;                // spawn: índice em Scene.prefabs
    bool has_at;               // spawn: true = "at" (alvo), false = "position"
    Value pos[2];              // spawn "position", set_position, set_velocity, move, add_velocity
    bool axis_on[2];           // set_velocity/add_velocity: quais eixos mudam (x, y)
    bool has_free_cell;        // spawn e set_position: posição numa casa livre
    FreeCell free_cell;
    bool has_forward_speed;    // spawn: velocidade na direção da rotação do "at"
    Value forward_speed;       // spawn; add_velocity_forward: quanto somar
    bool has_forward_offset;   // spawn: deslocamento na direção da rotação do "at"
    Value forward_offset;
    bool has_max_speed;        // add_velocity_forward: limite da rapidez
    Value max_speed;
    Value offset[2];           // spawn: somado à posição
    bool has_velocity;         // spawn: sobrescreve a velocidade do prefab
    Value vel[2];              // spawn
    bool has_lifetime;         // spawn: sobrescreve o lifetime do prefab
    Value lifetime;            // spawn
    bool has_random;           // spawn "random_offset"
    float range_x[2], range_y[2]; // random_velocity e spawn "random_offset"
    int axis;                  // reflect: AXIS_*
    float max_angle;           // reflect "angle_from_offset", em graus (0 = não usa)
    int timer;                 // start_timer: índice em Scene.timers
    int state;                 // set_state: índice em Scene.states
    // rotate ("by") e set_rotation ("angle") usam `value`.
} RuleAction;

typedef struct {
    RuleEvent when;
    uint32_t active_in;        // estados em que a regra vale; 0 = todos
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

    int state_count;           // 0 = a cena não usa estados
    char states[MAX_STATES][MAX_NAME];   // o primeiro é o estado inicial

    int timer_count;
    char timers[MAX_TIMERS][MAX_NAME];

    // "camera": a visão segue uma entidade, sem sair de "bounds".
    bool has_camera;
    char camera_follow[MAX_NAME];
    bool has_bounds;
    float bounds[4];           // x_min, y_min, x_max, y_max: o mundo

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

// main.c — ponto de entrada e loop principal da engine.
//
// Fluxo:
//   1. Lê e valida a cena JSON (scene.c). Se houver erro, imprime e sai.
//   2. Abre a janela e carrega as imagens (a não ser no modo sem tela).
//   3. Loop: lê a entrada, avança a simulação (world.c) em passos de tempo
//      FIXO e desenha.
//
// Por que tempo fixo? Se a simulação usasse o tempo real de cada quadro, o
// resultado mudaria conforme a velocidade do computador. Com passo fixo
// (ex.: sempre 1/60 s), a mesma entrada produz o mesmo estado — o que é
// essencial para comparar execuções e para a IA reproduzir o que viu.
//
// Uso:
//   engine [cena.json] [--check] [--frames N] [--inputs entradas.json]
//          [--screenshot quadro.png] [--dump-state estado.json]
//
//   cena.json      arquivo da cena; "-" lê da entrada padrão.
//   --check        só valida a cena e sai (código 0 = ok, 1 = erro). Não abre janela.
//   --frames N     roda N passos (1 a 100000000) e termina. Cada quadro avança
//                  exatamente um passo, sem depender do relógio (determinístico). Sem
//                  --screenshot, nem abre janela: roda "sem tela" (headless).
//   --inputs F     usa as entradas gravadas em F em vez do teclado (ver replay.h);
//                  com --check, valida também esse arquivo.
//   --screenshot F com --frames, abre janela e salva uma imagem do último quadro.
//   --dump-state F com --frames, salva o estado final (variáveis e entidades)
//                  em JSON ("-" escreve na saída padrão).
//
// Códigos de saída: 0 = ok, 1 = erro na cena/entradas/arquivos (detalhes em
// JSON na saída padrão), 2 = erro de uso na linha de comando (texto em stderr).
// Cada opção só pode aparecer uma vez.
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json_check.h"
#include "raylib.h"
#include "replay.h"
#include "rlgl.h"
#include "scene.h"
#include "world.h"

#if defined(PLATFORM_WEB)
#include <emscripten/emscripten.h>
#endif

#define DEFAULT_SCENE "scenes/exemplo.json"

// Maior intervalo de tempo que aceitamos num quadro. Se o programa travar
// por um segundo (ex.: janela arrastada), não queremos simular dezenas de
// passos de uma vez — isso é a "espiral da morte" do loop de tempo fixo.
#define MAX_FRAME_TIME 0.25

// Limite de --frames: 100 milhões de passos (~19 dias de jogo a 60/s).
#define MAX_FRAMES 100000000LL

// Tudo o que o loop precisa, num lugar só (no navegador o loop é uma
// função chamada pelo browser, então o estado não pode viver na pilha).
typedef struct {
    Scene scene;               // a cena como veio do arquivo (não muda)
    World world;               // o jogo rodando
    Texture2D textures[MAX_SPRITES];
    float step;            // duração de um passo, em segundos (1 / tick_rate)
    double accumulator;    // tempo real acumulado ainda não simulado
    long long ticks;       // passos simulados desde o início
    long long frame_limit; // 0 = sem limite (modo interativo)
    bool headless;         // true = sem janela
    const Replay *replay;  // NULL = usa o teclado
    const char *screenshot_path;
    bool screenshot_failed;
} Engine;

static Engine engine;
static Replay replay;          // grande demais para a pilha
static JsonErrors errors;

// ---------------------------------------------------------------------------
// Entrada. A simulação só enxerga as ações (um bit por ação), nunca o
// teclado diretamente: assim a mesma simulação roda com teclado ou com
// entradas gravadas.
// ---------------------------------------------------------------------------

static uint32_t read_keyboard(const Scene *s) {
    uint32_t held = 0;
    for (int i = 0; i < s->action_count; i++) {
        for (int k = 0; k < s->actions[i].key_count; k++) {
            if (IsKeyDown(s->actions[i].keys[k])) held |= 1u << i;
        }
    }
    return held;
}

static uint32_t input_for_tick(const Engine *g) {
    if (g->replay != NULL) return replay_input_at(g->replay, g->ticks);
    if (g->headless) return 0;
    return read_keyboard(&g->scene);
}

static void step_once(Engine *g) {
    world_step(&g->world, &g->scene, input_for_tick(g), g->step);
    g->ticks++;
}

// ---------------------------------------------------------------------------
// Desenho: mostra o estado atual. Não altera nada da simulação.
// ---------------------------------------------------------------------------

static Color to_color(SceneColor c) { return (Color){c.r, c.g, c.b, c.a}; }

// Triângulo isósceles com a ponta para a "frente" (para cima com rotação
// 0), girado em torno do centro. Só desenho: sinf/cosf aqui não afetam a
// simulação.
static void draw_triangle(float x, float y, const Entity *e) {
    float a = e->rotation * DEG2RAD, c = cosf(a), s = sinf(a);
    float px[3] = {0, -e->shape_w / 2, e->shape_w / 2};
    float py[3] = {-e->shape_h / 2, e->shape_h / 2, e->shape_h / 2};
    Vector2 v[3];
    for (int i = 0; i < 3; i++) v[i] = (Vector2){x + px[i] * c - py[i] * s, y + px[i] * s + py[i] * c};
    // A raylib quer os vértices em sentido anti-horário na tela: ponta,
    // canto esquerdo, canto direito.
    DrawTriangle(v[0], v[1], v[2], to_color(e->shape_color));
}

// (ox, oy): canto da câmera, subtraído da posição; 0,0 para "screen_space".
static void draw_entity(const Engine *g, const Entity *e, float ox, float oy) {
    float x = e->x - ox, y = e->y - oy;
    // Ordem dentro da entidade: forma, imagem, texto.
    if (e->shape == SHAPE_RECT && e->rotation == 0) {
        Rectangle r = {x - e->shape_w / 2, y - e->shape_h / 2, e->shape_w, e->shape_h};
        DrawRectangleRec(r, to_color(e->shape_color));
    } else if (e->shape == SHAPE_RECT) {
        // Girado em torno do centro: o canto do retângulo fica na origem dada.
        Rectangle r = {x, y, e->shape_w, e->shape_h};
        DrawRectanglePro(r, (Vector2){e->shape_w / 2, e->shape_h / 2}, e->rotation, to_color(e->shape_color));
    } else if (e->shape == SHAPE_TRIANGLE) {
        draw_triangle(x, y, e);
    } else if (e->shape == SHAPE_CIRCLE) {
        DrawCircleV((Vector2){x, y}, e->radius, to_color(e->shape_color));
    }
    if (e->has_sprite) {
        Texture2D tex = g->textures[e->sprite];
        float w = (float)tex.width * e->scale;
        float h = (float)tex.height * e->scale;
        // Origem no centro da imagem: a posição da entidade é o centro dela,
        // e a rotação gira em torno do centro.
        Rectangle src = {0, 0, (float)tex.width, (float)tex.height};
        Rectangle dst = {x, y, w, h};
        Vector2 origin = {w / 2.0f, h / 2.0f};
        DrawTexturePro(tex, src, dst, origin, e->rotation + e->sprite_rotation, to_color(e->tint));
    }
    if (e->has_text) {
        char text[MAX_TEXT * 4];
        world_text(&g->world, &g->scene, e, text, sizeof text);
        int w = MeasureText(text, e->text_size);
        DrawText(text, (int)x - w / 2, (int)y - e->text_size / 2, e->text_size,
                 to_color(e->text_color));
    }
}

static void draw(const Engine *g) {
    ClearBackground(to_color(g->scene.background));
    // Ordem de desenho: "layer" menor primeiro; empate fica na ordem de
    // criação (ordenação por inserção, que é estável).
    static int order[MAX_WORLD_ENTITIES];
    const World *w = &g->world;
    for (int i = 0; i < w->count; i++) {
        int j = i;
        while (j > 0 && w->entities[order[j - 1]].layer > w->entities[i].layer) {
            order[j] = order[j - 1];
            j--;
        }
        order[j] = i;
    }
    for (int i = 0; i < w->count; i++) {
        // Escondida (hide) ou fora do estado atual (active_in): não aparece.
        // Com "camera", o mundo é desenhado deslocado; o HUD ("screen_space") não.
        const Entity *e = &w->entities[order[i]];
        if (!e->visible || !world_entity_active(w, e)) continue;
        if (e->screen_space) draw_entity(g, e, 0, 0);
        else draw_entity(g, e, w->cam_x, w->cam_y);
    }
}

// ---------------------------------------------------------------------------
// Estado em texto: o que a IA lê para saber o que aconteceu, sem precisar
// interpretar uma imagem.
// ---------------------------------------------------------------------------

// Falha ao gravar um arquivo de saída: erro no mesmo formato JSON da cena.
static void print_write_error(const char *path, const char *what) {
    JsonErrors e = {0};
    jc_error(&e, "$", "file_write_failed", "não foi possível gravar %s em %s", what, path);
    jc_print_errors(path, &e);
}

#if !defined(PLATFORM_WEB)
// Fim de uma execução com --frames que deu certo. Toda resposta da engine
// é um documento JSON em stdout; se o estado já foi para stdout
// (--dump-state -), ele é a resposta e não imprimimos outro.
static void print_run_ok(const Engine *g, const char *scene_path, const char *dump_path) {
    if (dump_path != NULL && strcmp(dump_path, "-") == 0) return;
    fputs("{\"ok\":true,\"file\":", stdout);
    json_write_string(stdout, scene_path);
    printf(",\"ticks\":%lld", g->ticks);
    if (g->screenshot_path != NULL) {
        fputs(",\"screenshot\":", stdout);
        json_write_string(stdout, g->screenshot_path);
    }
    if (dump_path != NULL) {
        fputs(",\"dump_state\":", stdout);
        json_write_string(stdout, dump_path);
    }
    fputs("}\n", stdout);
}

// Devolve false (e imprime o erro) se não conseguiu gravar o arquivo.
static bool dump_state(const Engine *g, const char *path) {
    bool to_stdout = strcmp(path, "-") == 0;
    FILE *f = to_stdout ? stdout : fopen(path, "w");
    if (f == NULL) {
        print_write_error(path, "o estado");
        return false;
    }
    world_dump(&g->world, &g->scene, f);
    // Disco cheio e afins só aparecem aqui, no fflush/fclose.
    bool ok = fflush(f) == 0 && !ferror(f);
    if (!to_stdout && fclose(f) != 0) ok = false;
    if (!ok) print_write_error(path, "o estado");
    return ok;
}
#endif

static bool save_screenshot(const char *path) {
    // Lê o quadro ainda no buffer de desenho, antes da troca de buffers.
    rlDrawRenderBatchActive();  // garante que tudo já foi enviado para a GPU
    Image shot = LoadImageFromScreen();
    bool ok = ExportImage(shot, path);
    if (!ok) print_write_error(path, "a imagem");
    UnloadImage(shot);
    return ok;
}

// ---------------------------------------------------------------------------
// Um quadro do loop com janela.
// ---------------------------------------------------------------------------

static void frame(void) {
    Engine *g = &engine;

    if (g->frame_limit > 0) {
        // Modo determinístico: um passo por quadro, ignorando o relógio.
        step_once(g);
    } else {
        // Modo normal: acumula o tempo real e consome em passos fixos.
        double elapsed = GetFrameTime();
        if (elapsed > MAX_FRAME_TIME) elapsed = MAX_FRAME_TIME;
        g->accumulator += elapsed;
        while (g->accumulator >= g->step) {
            step_once(g);
            g->accumulator -= g->step;
        }
    }

    BeginDrawing();
    draw(g);
    bool last_frame = g->frame_limit > 0 && g->ticks >= g->frame_limit;
    if (last_frame && g->screenshot_path != NULL && !save_screenshot(g->screenshot_path))
        g->screenshot_failed = true;
    EndDrawing();
}

// ---------------------------------------------------------------------------

// A raylib escreve seus avisos em stdout, o que misturaria texto solto no
// JSON da resposta. Mandamos esses avisos para stderr.
static void log_to_stderr(int level, const char *fmt, va_list args) {
    const char *name = level >= LOG_ERROR ? "ERRO" : level >= LOG_WARNING ? "AVISO" : "INFO";
    fprintf(stderr, "raylib %s: ", name);
    vfprintf(stderr, fmt, args);
    fputc('\n', stderr);
}

// Erro de uso: explica o problema em stderr e devolve o código de saída 2.
static int usage_error(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    fputs("erro: ", stderr);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputs("\n"
          "uso: engine [cena.json|-] [--check] [--frames N] [--inputs entradas.json]\n"
          "            [--screenshot quadro.png] [--dump-state estado.json|-]\n", stderr);
    return 2;
}

// Lê N de --frames: só dígitos, de 1 a MAX_FRAMES. "3abc", "", "-5" e
// números enormes são recusados (strtoll sozinho aceitaria "3abc" como 3).
static bool parse_frames(const char *text, long long *out) {
    if (text[0] < '0' || text[0] > '9') return false;
    char *end;
    errno = 0;
    long long n = strtoll(text, &end, 10);
    if (errno != 0 || *end != '\0' || n < 1 || n > MAX_FRAMES) return false;
    *out = n;
    return true;
}

// Guarda o valor de uma opção que só pode aparecer uma vez.
static bool set_once(const char **slot, const char *value) {
    if (*slot != NULL) return false;
    *slot = value;
    return true;
}

int main(int argc, char **argv) {
    const char *scene_path = NULL;
    const char *inputs_path = NULL;
    const char *dump_path = NULL;
    const char *frames_text = NULL;
    bool check_only = false;
    Engine *g = &engine;

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        bool takes_value = strcmp(arg, "--frames") == 0 || strcmp(arg, "--screenshot") == 0 ||
                           strcmp(arg, "--inputs") == 0 || strcmp(arg, "--dump-state") == 0;
        if (takes_value) {
            if (i + 1 >= argc) return usage_error("%s precisa de um valor", arg);
            const char *value = argv[++i];
            const char **slot = strcmp(arg, "--frames") == 0       ? &frames_text
                                : strcmp(arg, "--screenshot") == 0 ? &g->screenshot_path
                                : strcmp(arg, "--inputs") == 0     ? &inputs_path
                                                                   : &dump_path;
            if (!set_once(slot, value)) return usage_error("opção %s repetida", arg);
        } else if (strcmp(arg, "--check") == 0) {
            if (check_only) return usage_error("opção %s repetida", arg);
            check_only = true;
        } else if (arg[0] == '-' && arg[1] != '\0') {  // "-" sozinho é a entrada padrão
            return usage_error("opção desconhecida: %s", arg);
        } else if (!set_once(&scene_path, arg)) {
            return usage_error("mais de um arquivo de cena (%s); passe só um", arg);
        }
    }
    if (scene_path == NULL) scene_path = DEFAULT_SCENE;
    if (frames_text != NULL && !parse_frames(frames_text, &g->frame_limit)) {
        return usage_error("--frames espera inteiro de 1 a %lld, veio \"%s\"", MAX_FRAMES, frames_text);
    }
    if ((g->screenshot_path || dump_path) && g->frame_limit == 0) {
        return usage_error("--screenshot e --dump-state precisam de --frames N");
    }
    if (strcmp(scene_path, "-") == 0 && inputs_path != NULL && strcmp(inputs_path, "-") == 0) {
        return usage_error("cena e --inputs não podem ler os dois da entrada padrão (-)");
    }

    // 1. Cena (e entradas gravadas, se houver)
    if (!scene_load(scene_path, &g->scene, &errors)) {
        jc_print_errors(scene_path, &errors);
        return 1;
    }
    if (inputs_path != NULL) {
        if (!replay_load(inputs_path, &g->scene, &replay, &errors)) {
            jc_print_errors(inputs_path, &errors);
            return 1;
        }
        g->replay = &replay;
    }
    if (check_only) {
        fputs("{\"ok\":true,\"file\":", stdout);
        json_write_string(stdout, scene_path);
        printf(",\"version\":%d,\"entities\":%d,\"sprites\":%d,\"prefabs\":%d,\"rules\":%d}\n",
               g->scene.version, g->scene.entity_count, g->scene.sprite_count,
               g->scene.prefab_count, g->scene.rule_count);
        return 0;
    }
    g->step = 1.0f / (float)g->scene.tick_rate;
    world_init(&g->world, &g->scene);

    // 2. Sem tela: só simulação, nenhuma janela nem GPU. É o modo mais
    //    rápido para testes automáticos e para a IA conferir o resultado.
#if !defined(PLATFORM_WEB)
    if (g->frame_limit > 0 && g->screenshot_path == NULL) {
        g->headless = true;
        while (g->ticks < g->frame_limit) step_once(g);
        if (dump_path != NULL && !dump_state(g, dump_path)) return 1;  // erro já impresso
        print_run_ok(g, scene_path, dump_path);
        return 0;
    }
#endif

    // 3. Janela e imagens
    SetTraceLogLevel(LOG_WARNING);  // menos texto no terminal
    SetTraceLogCallback(log_to_stderr);
    InitWindow(g->scene.width, g->scene.height, g->scene.title);
    for (int i = 0; i < g->scene.sprite_count; i++) {
        g->textures[i] = LoadTexture(g->scene.sprites[i].path);
        if (g->textures[i].id == 0) {
            char p[MAX_ERROR_TEXT];
            jc_child_path(p, sizeof p, "$.sprites", g->scene.sprites[i].name);
            jc_error(&errors, p, "image_load_failed",
                     "falha ao carregar a imagem %s (formato não suportado?)", g->scene.sprites[i].path);
            jc_print_errors(scene_path, &errors);
            CloseWindow();
            return 1;
        }
        // Filtro "ponto": pixel art ampliada continua nítida, sem borrar.
        SetTextureFilter(g->textures[i], TEXTURE_FILTER_POINT);
    }

    // 4. Loop
    int rc = 0;
#if defined(PLATFORM_WEB)
    // No navegador quem chama o loop é o browser, uma vez por quadro de tela.
    emscripten_set_main_loop(frame, 0, 1);
#else
    // No modo --frames não limitamos a velocidade: roda o mais rápido possível.
    if (g->frame_limit == 0) SetTargetFPS(60);
    while (!WindowShouldClose() && !(g->frame_limit > 0 && g->ticks >= g->frame_limit)) frame();
    // Se o screenshot falhou, o erro já saiu em stdout; não imprimimos um
    // segundo documento JSON depois dele.
    if (g->screenshot_failed) rc = 1;
    else if (dump_path != NULL && !dump_state(g, dump_path)) rc = 1;
    else if (g->frame_limit > 0) print_run_ok(g, scene_path, dump_path);
#endif

    for (int i = 0; i < g->scene.sprite_count; i++) UnloadTexture(g->textures[i]);
    CloseWindow();
    return rc;
}

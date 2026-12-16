// main.c — ponto de entrada e loop principal da engine.
//
// Fluxo:
//   1. Lê e valida a cena JSON (scene.c). Se houver erro, imprime e sai.
//   2. Abre a janela e carrega as imagens.
//   3. Loop: lê o teclado, avança a simulação em passos de tempo FIXO e desenha.
//
// Por que tempo fixo? Se a simulação usasse o tempo real de cada quadro, o
// resultado mudaria conforme a velocidade do computador. Com passo fixo
// (ex.: sempre 1/60 s), a mesma entrada produz o mesmo estado — o que é
// essencial para comparar execuções e para a IA reproduzir o que viu.
//
// Uso:
//   engine [cena.json] [--check] [--frames N] [--screenshot arquivo.png]
//
//   --check        só valida a cena e sai (código 0 = ok, 1 = erro). Não abre janela.
//   --frames N     roda N quadros e fecha. Nesse modo cada quadro avança
//                  exatamente um passo, sem depender do relógio (determinístico).
//   --screenshot   com --frames, salva uma imagem do último quadro.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "raylib.h"
#include "rlgl.h"
#include "scene.h"

#if defined(PLATFORM_WEB)
#include <emscripten/emscripten.h>
#endif

#define DEFAULT_SCENE "scenes/exemplo.json"

// Maior intervalo de tempo que aceitamos num quadro. Se o programa travar
// por um segundo (ex.: janela arrastada), não queremos simular 60 passos
// de uma vez — isso é a "espiral da morte" do loop de tempo fixo.
#define MAX_FRAME_TIME 0.25f

// Estado do teclado num passo de simulação. A simulação só enxerga isto,
// nunca o teclado diretamente: assim dá para gravar e reproduzir entradas.
typedef struct {
    bool left, right, up, down;
} InputState;

// Tudo o que o loop precisa, num lugar só (no navegador o loop é uma
// função chamada pelo browser, então o estado não pode viver na pilha).
typedef struct {
    Scene scene;
    Texture2D textures[MAX_SPRITES];
    float step;            // duração de um passo, em segundos (1 / tick_rate)
    float accumulator;     // tempo real acumulado ainda não simulado
    long ticks;            // passos simulados desde o início
    long frames;           // quadros desenhados
    long frame_limit;      // 0 = sem limite
    const char *screenshot_path;
} Engine;

static Engine engine;

// ---------------------------------------------------------------------------
// Entrada
// ---------------------------------------------------------------------------

static InputState read_input(void) {
    InputState in;
    in.left  = IsKeyDown(KEY_LEFT)  || IsKeyDown(KEY_A);
    in.right = IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D);
    in.up    = IsKeyDown(KEY_UP)    || IsKeyDown(KEY_W);
    in.down  = IsKeyDown(KEY_DOWN)  || IsKeyDown(KEY_S);
    return in;
}

// ---------------------------------------------------------------------------
// Simulação: avança o mundo exatamente `dt` segundos.
// ---------------------------------------------------------------------------

static void update(Scene *s, InputState in, float dt) {
    for (int i = 0; i < s->entity_count; i++) {
        Entity *e = &s->entities[i];

        // Movimento constante declarado na cena.
        e->x += e->vx * dt;
        e->y += e->vy * dt;

        // Movimento pelo teclado, se a entidade tiver "input".
        if (e->has_input) {
            float dx = (float)(in.right - in.left);
            float dy = (float)(in.down - in.up);
            e->x += dx * e->input_speed * dt;
            e->y += dy * e->input_speed * dt;
        }
    }
}

// ---------------------------------------------------------------------------
// Desenho: mostra o estado atual. Não altera nada da simulação.
// ---------------------------------------------------------------------------

static Color to_color(SceneColor c) { return (Color){c.r, c.g, c.b, c.a}; }

static void draw(const Scene *s, const Texture2D *textures) {
    ClearBackground(to_color(s->background));
    for (int i = 0; i < s->entity_count; i++) {
        const Entity *e = &s->entities[i];
        Texture2D tex = textures[e->sprite];
        float w = (float)tex.width * e->scale;
        float h = (float)tex.height * e->scale;
        // Origem no centro da imagem: a posição da entidade é o centro dela,
        // e a rotação gira em torno do centro.
        Rectangle src = {0, 0, (float)tex.width, (float)tex.height};
        Rectangle dst = {e->x, e->y, w, h};
        Vector2 origin = {w / 2.0f, h / 2.0f};
        DrawTexturePro(tex, src, dst, origin, e->rotation, to_color(e->tint));
    }
}

// ---------------------------------------------------------------------------
// Um quadro do loop principal.
// ---------------------------------------------------------------------------

static void frame(void) {
    Engine *g = &engine;
    InputState in = read_input();

    if (g->frame_limit > 0) {
        // Modo determinístico: um passo por quadro, ignorando o relógio.
        update(&g->scene, in, g->step);
        g->ticks++;
    } else {
        // Modo normal: acumula o tempo real e consome em passos fixos.
        float elapsed = GetFrameTime();
        if (elapsed > MAX_FRAME_TIME) elapsed = MAX_FRAME_TIME;
        g->accumulator += elapsed;
        while (g->accumulator >= g->step) {
            update(&g->scene, in, g->step);
            g->accumulator -= g->step;
            g->ticks++;
        }
    }

    BeginDrawing();
    draw(&g->scene, g->textures);
    g->frames++;

    bool last_frame = g->frame_limit > 0 && g->frames >= g->frame_limit;
    if (last_frame && g->screenshot_path != NULL) {
        rlDrawRenderBatchActive();  // garante que tudo já foi enviado para a GPU
        Image shot = LoadImageFromScreen();
        if (!ExportImage(shot, g->screenshot_path)) {
            fprintf(stderr, "{\"error\":\"screenshot\",\"message\":\"falha ao salvar %s\"}\n",
                    g->screenshot_path);
        }
        UnloadImage(shot);
    }
    EndDrawing();
}

#if !defined(PLATFORM_WEB)
static bool should_close(void) {
    if (WindowShouldClose()) return true;
    return engine.frame_limit > 0 && engine.frames >= engine.frame_limit;
}
#endif

// ---------------------------------------------------------------------------

static void usage(void) {
    fprintf(stderr, "uso: engine [cena.json] [--check] [--frames N] [--screenshot arquivo.png]\n");
}

int main(int argc, char **argv) {
    const char *scene_path = DEFAULT_SCENE;
    bool check_only = false;
    Engine *g = &engine;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--check") == 0) {
            check_only = true;
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            g->frame_limit = strtol(argv[++i], NULL, 10);
            if (g->frame_limit <= 0) { usage(); return 2; }
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            g->screenshot_path = argv[++i];
        } else if (argv[i][0] == '-') {
            usage();
            return 2;
        } else {
            scene_path = argv[i];
        }
    }

    // 1. Cena
    static SceneErrors errors;  // static: a struct é grande para a pilha
    if (!scene_load(scene_path, &g->scene, &errors)) {
        scene_print_errors(scene_path, &errors);
        return 1;
    }
    if (check_only) {
        printf("{\"ok\":true,\"file\":\"%s\",\"entities\":%d,\"sprites\":%d}\n", scene_path,
               g->scene.entity_count, g->scene.sprite_count);
        return 0;
    }
    g->step = 1.0f / (float)g->scene.tick_rate;

    // 2. Janela e imagens
    SetTraceLogLevel(LOG_WARNING);  // menos texto no terminal
    InitWindow(g->scene.width, g->scene.height, g->scene.title);
    for (int i = 0; i < g->scene.sprite_count; i++) {
        g->textures[i] = LoadTexture(g->scene.sprites[i].path);
        if (g->textures[i].id == 0) {
            fprintf(stderr, "{\"error\":\"asset\",\"path\":\"$.sprites.%s\",\"message\":\"falha ao carregar %s\"}\n",
                    g->scene.sprites[i].name, g->scene.sprites[i].path);
            CloseWindow();
            return 1;
        }
        // Filtro "ponto": pixel art ampliada continua nítida, sem borrar.
        SetTextureFilter(g->textures[i], TEXTURE_FILTER_POINT);
    }

    // 3. Loop
#if defined(PLATFORM_WEB)
    // No navegador quem chama o loop é o browser, uma vez por quadro de tela.
    emscripten_set_main_loop(frame, 0, 1);
#else
    SetTargetFPS(60);
    while (!should_close()) frame();
#endif

    for (int i = 0; i < g->scene.sprite_count; i++) UnloadTexture(g->textures[i]);
    CloseWindow();
    return 0;
}

// main.c — ponto de entrada e loop principal da engine.
//
// Fluxo:
//   1. Lê e valida a cena JSON (scene.c). Se houver erro, imprime e sai.
//   2. Abre a janela e carrega as imagens (a não ser no modo sem tela).
//   3. Loop: lê a entrada, avança a simulação em passos de tempo FIXO e desenha.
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
//   --check        só valida a cena e sai (código 0 = ok, 1 = erro). Não abre janela.
//   --frames N     roda N passos e termina. Cada quadro avança exatamente um
//                  passo, sem depender do relógio (determinístico). Sem
//                  --screenshot, nem abre janela: roda "sem tela" (headless).
//   --inputs F     usa as entradas gravadas em F em vez do teclado (ver replay.h).
//   --screenshot F com --frames, salva uma imagem do último quadro.
//   --dump-state F com --frames, salva o estado final das entidades em JSON
//                  ("-" escreve na saída padrão).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "raylib.h"
#include "replay.h"
#include "rlgl.h"
#include "scene.h"

#if defined(PLATFORM_WEB)
#include <emscripten/emscripten.h>
#endif

#define DEFAULT_SCENE "scenes/exemplo.json"

// Maior intervalo de tempo que aceitamos num quadro. Se o programa travar
// por um segundo (ex.: janela arrastada), não queremos simular dezenas de
// passos de uma vez — isso é a "espiral da morte" do loop de tempo fixo.
#define MAX_FRAME_TIME 0.25

// Tudo o que o loop precisa, num lugar só (no navegador o loop é uma
// função chamada pelo browser, então o estado não pode viver na pilha).
typedef struct {
    Scene scene;
    Texture2D textures[MAX_SPRITES];
    float step;            // duração de um passo, em segundos (1 / tick_rate)
    double accumulator;    // tempo real acumulado ainda não simulado
    long ticks;            // passos simulados desde o início
    long frame_limit;      // 0 = sem limite (modo interativo)
    bool headless;         // true = sem janela
    const Replay *replay;  // NULL = usa o teclado
    const char *screenshot_path;
} Engine;

static Engine engine;
static Replay replay;          // grande demais para a pilha
static SceneErrors errors;

// ---------------------------------------------------------------------------
// Entrada. A simulação só enxerga InputState, nunca o teclado diretamente:
// assim a mesma simulação roda com teclado ou com entradas gravadas.
// ---------------------------------------------------------------------------

static InputState read_keyboard(void) {
    InputState in;
    in.left  = IsKeyDown(KEY_LEFT)  || IsKeyDown(KEY_A);
    in.right = IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D);
    in.up    = IsKeyDown(KEY_UP)    || IsKeyDown(KEY_W);
    in.down  = IsKeyDown(KEY_DOWN)  || IsKeyDown(KEY_S);
    return in;
}

static InputState input_for_tick(const Engine *g) {
    if (g->replay != NULL) return replay_input_at(g->replay, g->ticks);
    if (g->headless) return (InputState){0};
    return read_keyboard();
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

        // Movimento pelo teclado (ou replay), se a entidade tiver "input".
        if (e->has_input) {
            float dx = (float)(in.right - in.left);
            float dy = (float)(in.down - in.up);
            e->x += dx * e->input_speed * dt;
            e->y += dy * e->input_speed * dt;
        }
    }
}

static void step_once(Engine *g) {
    update(&g->scene, input_for_tick(g), g->step);
    g->ticks++;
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
// Estado em texto: o que a IA lê para saber o que aconteceu, sem precisar
// interpretar uma imagem.
// ---------------------------------------------------------------------------

#if !defined(PLATFORM_WEB)
static bool dump_state(const Engine *g, const char *path) {
    FILE *f = strcmp(path, "-") == 0 ? stdout : fopen(path, "w");
    if (f == NULL) return false;
    fprintf(f, "{\"tick\":%ld,\"time\":%.9g,\"entities\":[", g->ticks,
            (double)g->ticks / g->scene.tick_rate);
    for (int i = 0; i < g->scene.entity_count; i++) {
        const Entity *e = &g->scene.entities[i];
        fputs(i ? ",\n  {\"id\":" : "\n  {\"id\":", f);
        json_write_string(f, e->id);
        // %.9g: 9 dígitos garantem que o float volta ao mesmo valor exato.
        fprintf(f, ",\"position\":[%.9g,%.9g],\"velocity\":[%.9g,%.9g],\"rotation\":%.9g}",
                (double)e->x, (double)e->y, (double)e->vx, (double)e->vy, (double)e->rotation);
    }
    fputs("\n]}\n", f);
    if (f != stdout) fclose(f);
    return true;
}
#endif

static void save_screenshot(const char *path) {
    // Lê o quadro ainda no buffer de desenho, antes da troca de buffers.
    rlDrawRenderBatchActive();  // garante que tudo já foi enviado para a GPU
    Image shot = LoadImageFromScreen();
    if (!ExportImage(shot, path)) {
        fputs("{\"ok\":false,\"error\":\"screenshot\",\"file\":", stderr);
        json_write_string(stderr, path);
        fputs("}\n", stderr);
    }
    UnloadImage(shot);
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
    draw(&g->scene, g->textures);
    bool last_frame = g->frame_limit > 0 && g->ticks >= g->frame_limit;
    if (last_frame && g->screenshot_path != NULL) save_screenshot(g->screenshot_path);
    EndDrawing();
}

// ---------------------------------------------------------------------------

static void usage(void) {
    fprintf(stderr,
            "uso: engine [cena.json] [--check] [--frames N] [--inputs entradas.json]\n"
            "            [--screenshot quadro.png] [--dump-state estado.json|-]\n");
}

int main(int argc, char **argv) {
    const char *scene_path = DEFAULT_SCENE;
    const char *inputs_path = NULL;
    const char *dump_path = NULL;
    bool check_only = false;
    Engine *g = &engine;

    for (int i = 1; i < argc; i++) {
        bool has_value = i + 1 < argc;
        if (strcmp(argv[i], "--check") == 0) {
            check_only = true;
        } else if (strcmp(argv[i], "--frames") == 0 && has_value) {
            g->frame_limit = strtol(argv[++i], NULL, 10);
            if (g->frame_limit <= 0) { usage(); return 2; }
        } else if (strcmp(argv[i], "--screenshot") == 0 && has_value) {
            g->screenshot_path = argv[++i];
        } else if (strcmp(argv[i], "--inputs") == 0 && has_value) {
            inputs_path = argv[++i];
        } else if (strcmp(argv[i], "--dump-state") == 0 && has_value) {
            dump_path = argv[++i];
        } else if (argv[i][0] == '-') {
            usage();
            return 2;
        } else {
            scene_path = argv[i];
        }
    }
    if ((g->screenshot_path || dump_path) && g->frame_limit == 0) {
        fprintf(stderr, "--screenshot e --dump-state precisam de --frames N\n");
        return 2;
    }

    // 1. Cena (e entradas gravadas, se houver)
    if (!scene_load(scene_path, &g->scene, &errors)) {
        scene_print_errors(scene_path, &errors);
        return 1;
    }
    if (inputs_path != NULL) {
        if (!replay_load(inputs_path, &replay, &errors)) {
            scene_print_errors(inputs_path, &errors);
            return 1;
        }
        g->replay = &replay;
    }
    if (check_only) {
        fputs("{\"ok\":true,\"file\":", stdout);
        json_write_string(stdout, scene_path);
        printf(",\"entities\":%d,\"sprites\":%d}\n", g->scene.entity_count, g->scene.sprite_count);
        return 0;
    }
    g->step = 1.0f / (float)g->scene.tick_rate;

    // 2. Sem tela: só simulação, nenhuma janela nem GPU. É o modo mais
    //    rápido para testes automáticos e para a IA conferir o resultado.
#if !defined(PLATFORM_WEB)
    if (g->frame_limit > 0 && g->screenshot_path == NULL) {
        g->headless = true;
        while (g->ticks < g->frame_limit) step_once(g);
        if (dump_path != NULL && !dump_state(g, dump_path)) return 1;
        return 0;
    }
#endif

    // 3. Janela e imagens
    SetTraceLogLevel(LOG_WARNING);  // menos texto no terminal
    InitWindow(g->scene.width, g->scene.height, g->scene.title);
    for (int i = 0; i < g->scene.sprite_count; i++) {
        g->textures[i] = LoadTexture(g->scene.sprites[i].path);
        if (g->textures[i].id == 0) {
            fputs("{\"ok\":false,\"file\":", stdout);
            json_write_string(stdout, scene_path);
            fputs(",\"errors\":[{\"path\":", stdout);
            char p[MAX_ERROR_TEXT];
            snprintf(p, sizeof p, "$.sprites.%s", g->scene.sprites[i].name);
            json_write_string(stdout, p);
            fputs(",\"message\":\"falha ao carregar a imagem (formato não suportado?)\"}]}\n", stdout);
            CloseWindow();
            return 1;
        }
        // Filtro "ponto": pixel art ampliada continua nítida, sem borrar.
        SetTextureFilter(g->textures[i], TEXTURE_FILTER_POINT);
    }

    // 4. Loop
#if defined(PLATFORM_WEB)
    // No navegador quem chama o loop é o browser, uma vez por quadro de tela.
    emscripten_set_main_loop(frame, 0, 1);
#else
    // No modo --frames não limitamos a velocidade: roda o mais rápido possível.
    if (g->frame_limit == 0) SetTargetFPS(60);
    while (!WindowShouldClose() && !(g->frame_limit > 0 && g->ticks >= g->frame_limit)) frame();
    if (dump_path != NULL) dump_state(g, dump_path);
#endif

    for (int i = 0; i < g->scene.sprite_count; i++) UnloadTexture(g->textures[i]);
    CloseWindow();
    return 0;
}

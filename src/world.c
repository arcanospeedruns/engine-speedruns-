// world.c — passo da simulação (ver world.h).
//
// Ordem de um passo (a mesma documentada em docs/formato-cena.md):
//   1. entrada: quais ações estão apertadas e quais foram apertadas agora
//   2. comportamentos de controle: axis_move define a velocidade
//   3. movimento: posição += velocidade * dt; com "body", gravidade e
//      sólidos, um eixo de cada vez
//   4. comportamentos de borda: clamp_to_window, bounce_window, wrap_window;
//      depois marca quem saiu da janela; destroy_offscreen
//   5. regras, na ordem da lista; dentro de cada regra, entidades em ordem
//      de criação
//   6. fim do passo: remove as destruídas, acrescenta as criadas por spawn
//      (na ordem em que foram pedidas) e aplica o restart, se pedido;
//      entidades presas ("attach_to") copiam a posição; a câmera anda
// Entidade marcada para destruir não dispara mais eventos no mesmo passo,
// mas continua valendo como alvo até o fim dele.
#include "world.h"

#include <math.h>
#include <string.h>

#include "rng.h"

// ---------------------------------------------------------------------------
// Ajudantes
// ---------------------------------------------------------------------------

static bool has_tag(const Entity *e, int tag) { return (e->tags >> tag) & 1u; }
static bool is_held(uint32_t held, int action) { return action >= 0 && ((held >> action) & 1u); }

// Meia largura e meia altura da entidade, usadas para bordas da janela:
// a caixa de colisão, se houver; senão a forma; senão um ponto.
static void half_size(const Entity *e, float *hw, float *hh) {
    if (e->has_collider) { *hw = e->box_w / 2; *hh = e->box_h / 2; }
    else if (e->shape == SHAPE_RECT) { *hw = e->shape_w / 2; *hh = e->shape_h / 2; }
    else if (e->shape == SHAPE_CIRCLE) { *hw = e->radius; *hh = e->radius; }
    else { *hw = 0; *hh = 0; }
}

// Retângulo que as regras de borda chamam de "janela": a própria janela
// ou, com "camera" + "bounds", o mundo inteiro (bounds). Entidades de HUD
// ("screen_space") sempre usam a janela.
static void border_rect(const Scene *s, const Entity *e, float r[4]) {
    if (s->has_bounds && !e->screen_space) {
        for (int i = 0; i < 4; i++) r[i] = s->bounds[i];
        return;
    }
    r[0] = 0;
    r[1] = 0;
    r[2] = (float)s->width;
    r[3] = (float)s->height;
}

// Bordas pelas quais a entidade está TOTALMENTE fora da janela (ou do mundo).
static unsigned outside_sides(const Entity *e, const Scene *s) {
    float hw, hh, r[4];
    half_size(e, &hw, &hh);
    border_rect(s, e, r);
    unsigned out = 0;
    if (e->x + hw < r[0]) out |= SIDE_LEFT;
    if (e->x - hw > r[2]) out |= SIDE_RIGHT;
    if (e->y + hh < r[1]) out |= SIDE_TOP;
    if (e->y - hh > r[3]) out |= SIDE_BOTTOM;
    return out;
}

// Sobreposição das caixas de colisão (encostar não conta).
static bool overlaps(const Entity *a, const Entity *b) {
    return fabsf(a->x - b->x) < (a->box_w + b->box_w) / 2 &&
           fabsf(a->y - b->y) < (a->box_h + b->box_h) / 2;
}

// Número como texto para {variáveis}: inteiros sem casas ("3"), os
// outros com até 6 algarismos significativos ("0.5").
static void format_number(double v, char *out, size_t size) {
    if (v == floor(v) && fabs(v) < 1e15) snprintf(out, size, "%.0f", v == 0 ? 0.0 : v);
    else snprintf(out, size, "%g", v);
}

// ---------------------------------------------------------------------------
// Início e restart
// ---------------------------------------------------------------------------

// Procura uma entidade viva no mundo pelo id (-1 se não há).
static int find_live(const World *w, const char *id) {
    for (int i = 0; i < w->count; i++) {
        if (!w->entities[i].dead && strcmp(w->entities[i].id, id) == 0) return i;
    }
    return -1;
}

bool world_entity_frozen(const World *w, const Entity *e) {
    return (e->frozen_in >> w->state) & 1u;
}

static double det_sin_deg(double deg);
static double det_cos_deg(double deg);

// "attach_to": cada entidade presa vai para a posição da outra + offset e
// gira junto: o offset é girado pela rotação da outra e a rotação é
// copiada (uma chama atrás da nave continua atrás quando ela vira).
// Em ordem de criação. Se a outra sumiu e `kill_orphans`, a presa é
// destruída junto; parada ("frozen_in") não muda.
static void update_attachments(World *w, bool kill_orphans) {
    for (int i = 0; i < w->count; i++) {
        Entity *e = &w->entities[i];
        if (!e->has_attach || e->dead || world_entity_frozen(w, e)) continue;
        int p = find_live(w, e->attach);
        if (p < 0) {
            if (kill_orphans) e->dead = true;
            continue;
        }
        const Entity *parent = &w->entities[p];
        double dx = e->attach_dx, dy = e->attach_dy;
        if (parent->rotation != 0) {
            // Rotação no sentido horário (y para baixo).
            double c = det_cos_deg(parent->rotation), sn = det_sin_deg(parent->rotation);
            double rx = dx * c - dy * sn, ry = dx * sn + dy * c;
            dx = rx;
            dy = ry;
        }
        e->x = (float)(parent->x + dx);
        e->y = (float)(parent->y + dy);
        e->rotation = parent->rotation;
    }
}

// Câmera: centrada na entidade seguida, sem mostrar nada fora de "bounds".
// Se o mundo é menor que a janela num eixo, fica centrada nele.
static void update_camera(World *w, const Scene *s) {
    if (!s->has_camera) return;
    int f = find_live(w, s->camera_follow);
    if (f >= 0) {
        w->cam_x = w->entities[f].x - (float)s->width / 2;
        w->cam_y = w->entities[f].y - (float)s->height / 2;
    }
    if (!s->has_bounds) return;
    float W = (float)s->width, H = (float)s->height;
    const float *b = s->bounds;
    if (b[2] - b[0] <= W) w->cam_x = (b[0] + b[2] - W) / 2;
    else if (w->cam_x < b[0]) w->cam_x = b[0];
    else if (w->cam_x > b[2] - W) w->cam_x = b[2] - W;
    if (b[3] - b[1] <= H) w->cam_y = (b[1] + b[3] - H) / 2;
    else if (w->cam_y < b[1]) w->cam_y = b[1];
    else if (w->cam_y > b[3] - H) w->cam_y = b[3] - H;
}

static void world_reset(World *w, const Scene *s) {
    w->tick = 0;
    for (int i = 0; i < s->var_count; i++) w->vars[i] = s->vars[i].initial;
    w->count = s->entity_count;
    for (int i = 0; i < s->entity_count; i++) {
        w->entities[i] = s->entities[i];
        w->entities[i].outside = outside_sides(&w->entities[i], s);
    }
    w->pending_count = 0;
    w->next_spawn = 1;
    w->restart = false;
    w->state = 0;              // o primeiro de "states" é o inicial
    w->next_state = -1;
    w->state_tick = 0;
    update_attachments(w, false);
    update_camera(w, s);
}

void world_init(World *w, const Scene *s) {
    memset(w, 0, sizeof *w);
    w->rng = s->seed;
    world_reset(w, s);
}

bool world_entity_active(const World *w, const Entity *e) {
    return e->active_in == 0 || ((e->active_in >> w->state) & 1u);
}

// Vivo para as regras: não marcado para destruir e ativo no estado atual.
static bool alive(const World *w, const Entity *e) { return !e->dead && world_entity_active(w, e); }

// ---------------------------------------------------------------------------
// Seno e cosseno determinísticos
// ---------------------------------------------------------------------------

// sin/cos da biblioteca C podem diferir no último bit entre sistemas (glibc,
// musl do WebAssembly, Windows). Para o jogo dar o mesmo resultado em todo
// lugar, usamos a série de Taylor só com + e *, que o compilador não muda
// (-ffp-contract=off). Só é usada com |x| <= 90 graus (det_sin_deg reduz
// qualquer ângulo a essa faixa), onde 10 termos dão erro menor que 1e-15.
static double det_sin(double x) {
    double term = x, sum = x;
    for (int n = 1; n < 10; n++) {
        term *= -x * x / (double)((2 * n) * (2 * n + 1));
        sum += term;
    }
    return sum;
}

static double det_cos(double x) {
    double term = 1, sum = 1;
    for (int n = 1; n < 10; n++) {
        term *= -x * x / (double)((2 * n - 1) * (2 * n));
        sum += term;
    }
    return sum;
}

#define PI 3.14159265358979323846

// Seno de um ângulo qualquer em graus. fmod é exata (sem arredondamento),
// então a redução para [-90, 90] dá o mesmo resultado em todo lugar.
static double det_sin_deg(double deg) {
    double d = fmod(deg, 360.0);
    if (d > 180) d -= 360;
    else if (d < -180) d += 360;
    if (d > 90) d = 180 - d;            // sen(x) = sen(180 - x)
    else if (d < -90) d = -180 - d;
    return det_sin(d * PI / 180.0);
}

static double det_cos_deg(double deg) { return det_sin_deg(deg + 90.0); }

// Direção "para a frente" de uma rotação: 0 = para cima, 90 = para a
// direita (sentido horário, com y crescendo para baixo).
static void forward_dir(float rotation, double *dx, double *dy) {
    *dx = det_sin_deg(rotation);
    *dy = -det_cos_deg(rotation);
}

// Rotação guardada sempre em [0, 360).
static float wrap_degrees(double deg) {
    double d = fmod(deg, 360.0);
    if (d < 0) d += 360;
    return (float)d;
}

// ---------------------------------------------------------------------------
// Regras
// ---------------------------------------------------------------------------

// Entidades envolvidas no evento (índices em w->entities, -1 = nenhuma) e a
// última criada por spawn nesta execução da regra (índice em w->pending).
typedef struct {
    int a, b, self;
    int spawned;
} EventContext;

// Quantas entidades vivas (não destruídas) têm a tag. As criadas neste
// passo ainda não contam (entram no fim dele).
static int count_tag(const World *w, int tag) {
    int n = 0;
    for (int i = 0; i < w->count; i++) {
        if (!w->entities[i].dead && has_tag(&w->entities[i], tag)) n++;
    }
    return n;
}

static Entity *resolve_one(World *w, const Target *t, const EventContext *ctx);

// Propriedade de entidade lida por {"prop"} e pela condição de mesmo nome.
// Entidade que não existe (id já removido): 0.
static double read_prop(World *w, int prop, const Target *of, const EventContext *ctx) {
    const Entity *e = resolve_one(w, of, ctx);
    if (e == NULL) return 0;
    switch ((PropKind)prop) {
    case PROP_X: return e->x;
    case PROP_Y: return e->y;
    case PROP_VX: return e->vx;
    case PROP_VY: return e->vy;
    case PROP_ROTATION: return e->rotation;
    case PROP_ON_GROUND: return e->on_ground ? 1 : 0;
    }
    return 0;
}

// Calcula um valor (ver Value em scene.h). Sorteios avançam o gerador.
// `ctx` diz quem são "a", "b", "self" e "spawned" para {"prop"}.
static double eval(World *w, const Value *v, const EventContext *ctx) {
    double base = 0;
    switch (v->kind) {
    case VALUE_PROP: base = read_prop(w, v->prop, &v->of, ctx); break;
    case VALUE_NUMBER: return v->a;  // número fixo: sem mul/add
    case VALUE_VAR: base = w->vars[v->ref]; break;
    case VALUE_COUNT: base = count_tag(w, v->ref); break;
    case VALUE_RANDOM: base = rng_range(&w->rng, v->a, v->b); break;
    case VALUE_RANDOM_INT: base = rng_int(&w->rng, v->a, v->b); break;
    case VALUE_CHOICE:
        base = v->choices[(int)rng_int(&w->rng, 0, v->choice_count - 1)];
        break;
    }
    return base * v->mul + v->add;
}

// Limita a ±limit (e troca NaN por 0), para valores calculados não
// estourarem posições e variáveis.
static double clamp_limit(double v, double limit) {
    if (v != v) return 0;
    return v < -limit ? -limit : v > limit ? limit : v;
}

static float eval_coord(World *w, const Value *v, const EventContext *ctx) {
    return (float)clamp_limit(eval(w, v, ctx), NUMBER_LIMIT);
}

// Passos de lifetime/timer: arredondado para baixo, no mínimo 1.
static int eval_ticks(World *w, const Value *v, const EventContext *ctx) {
    double t = floor(clamp_limit(eval(w, v, ctx), 10000000));
    return t < 1 ? 1 : (int)t;
}

// Alvos de uma ação. Um alvo pode ser várias entidades ({"tag": ...});
// `out` recebe ponteiros e a função devolve quantas são.
// Uma entidade marcada com destroy continua sendo alvo até o fim do passo
// ("destroy b" e depois "spawn at b" cria na posição de b); só {"tag"}
// deixa de vê-la, como {"count"}.
static int resolve(World *w, const Target *t, const EventContext *ctx, Entity **out) {
    int i = -1;
    switch (t->kind) {
    case TARGET_A: i = ctx->a; break;
    case TARGET_B: i = ctx->b; break;
    case TARGET_SELF: i = ctx->self; break;
    case TARGET_SPAWNED:
        // A recém-criada ainda está em w->pending (entra no fim do passo).
        if (ctx->spawned < 0) return 0;
        out[0] = &w->pending[ctx->spawned];
        return 1;
    case TARGET_ID:
        // Por id; se já foi removida num passo anterior, a ação não faz nada.
        // Preferimos a viva, se houver outra com o mesmo id.
        for (int j = 0; j < w->count; j++) {
            if (strcmp(w->entities[j].id, t->id) != 0) continue;
            i = j;
            if (!w->entities[j].dead) break;
        }
        break;
    case TARGET_TAG: {
        // Todas as vivas com a tag, em ordem de criação (inclusive inativas).
        int n = 0;
        for (int j = 0; j < w->count; j++) {
            if (!w->entities[j].dead && has_tag(&w->entities[j], t->tag)) out[n++] = &w->entities[j];
        }
        return n;
    }
    }
    if (i < 0) return 0;
    out[0] = &w->entities[i];
    return 1;
}

// Alvo de uma entidade só ({"prop"}, on_ground). NULL se não há.
static Entity *resolve_one(World *w, const Target *t, const EventContext *ctx) {
    static Entity *one[MAX_WORLD_ENTITIES];
    return resolve(w, t, ctx, one) > 0 ? one[0] : NULL;
}

// "free_cell": sorteia uma casa da grade cujo centro não está dentro de
// nenhuma entidade com as tags de `avoid` (as vivas e as criadas neste
// passo), fora `ignore`. As casas livres são contadas linha por linha e o
// sorteio escolhe uma delas: um só número sorteado, sempre. false = sem casa livre.
static bool free_cell_pos(World *w, const FreeCell *f, const Entity *ignore, float *x, float *y) {
    static unsigned char used[MAX_FREE_GRID * MAX_FREE_GRID];
    memset(used, 0, (size_t)(f->cols * f->rows));
    for (int list = 0; list < 2; list++) {
        int n = list == 0 ? w->count : w->pending_count;
        for (int i = 0; i < n; i++) {
            const Entity *e = list == 0 ? &w->entities[i] : &w->pending[i];
            if (e->dead || e == ignore || (e->tags & f->avoid) == 0) continue;
            float hw, hh;
            half_size(e, &hw, &hh);
            // Colunas c cujo centro (origem + (c + 0.5) * casa) fica dentro da
            // caixa; um ponto (sem tamanho) ocupa a casa em que está.
            double gx0 = (e->x - hw - f->origin_x) / f->cell - 0.5;
            double gx1 = (e->x + hw - f->origin_x) / f->cell - 0.5;
            double gy0 = (e->y - hh - f->origin_y) / f->cell - 0.5;
            double gy1 = (e->y + hh - f->origin_y) / f->cell - 0.5;
            int c0 = hw > 0 ? (int)floor(gx0) + 1 : (int)floor(gx0 + 0.5);
            int c1 = hw > 0 ? (int)ceil(gx1) - 1 : c0;
            int r0 = hh > 0 ? (int)floor(gy0) + 1 : (int)floor(gy0 + 0.5);
            int r1 = hh > 0 ? (int)ceil(gy1) - 1 : r0;
            if (c0 < 0) c0 = 0;
            if (r0 < 0) r0 = 0;
            if (c1 > f->cols - 1) c1 = f->cols - 1;
            if (r1 > f->rows - 1) r1 = f->rows - 1;
            for (int r = r0; r <= r1; r++) {
                for (int c = c0; c <= c1; c++) used[r * f->cols + c] = 1;
            }
        }
    }
    int free_count = 0;
    for (int k = 0; k < f->cols * f->rows; k++) free_count += !used[k];
    if (free_count == 0) return false;
    int pick = (int)rng_int(&w->rng, 0, free_count - 1);
    for (int k = 0; k < f->cols * f->rows; k++) {
        if (used[k] || pick-- > 0) continue;
        *x = f->origin_x + ((float)(k % f->cols) + 0.5f) * f->cell;
        *y = f->origin_y + ((float)(k / f->cols) + 0.5f) * f->cell;
        return true;
    }
    return false;
}

// `src` é a entidade do "at" (NULL com "position"/"free_cell"): dá a
// direção de "forward_speed" e "forward_offset".
static void do_spawn(World *w, const Scene *s, const RuleAction *a, const Entity *src, float x,
                     float y, EventContext *ctx) {
    x += eval_coord(w, &a->offset[0], ctx);
    y += eval_coord(w, &a->offset[1], ctx);
    if (a->has_random) {
        // Sorteia sempre x e depois y: a ordem faz parte do determinismo.
        x += (float)rng_range(&w->rng, a->range_x[0], a->range_x[1]);
        y += (float)rng_range(&w->rng, a->range_y[0], a->range_y[1]);
    }
    float vx = 0, vy = 0;
    if (a->has_velocity) {
        vx = eval_coord(w, &a->vel[0], ctx);
        vy = eval_coord(w, &a->vel[1], ctx);
    }
    double fx = 0, fy = 0;
    if (src != NULL) forward_dir(src->rotation, &fx, &fy);
    if (src != NULL && a->has_forward_offset) {
        double d = eval(w, &a->forward_offset, ctx);
        x = (float)clamp_limit(x + fx * d, NUMBER_LIMIT);
        y = (float)clamp_limit(y + fy * d, NUMBER_LIMIT);
    }
    if (src != NULL && a->has_forward_speed) {
        double sp = eval(w, &a->forward_speed, ctx);
        vx = (float)clamp_limit(fx * sp, NUMBER_LIMIT);
        vy = (float)clamp_limit(fy * sp, NUMBER_LIMIT);
    }
    int lifetime = a->has_lifetime ? eval_ticks(w, &a->lifetime, ctx) : 0;
    if (w->count + w->pending_count >= MAX_WORLD_ENTITIES) {
        if (w->dropped_spawns++ == 0) w->first_drop_tick = w->total_ticks;
        ctx->spawned = -1;
        return;
    }
    ctx->spawned = w->pending_count;
    Entity *e = &w->pending[w->pending_count++];
    *e = s->prefabs[a->prefab].entity;
    snprintf(e->id, sizeof e->id, "%s#%lld", s->prefabs[a->prefab].name, w->next_spawn++);
    e->x = x;
    e->y = y;
    if (a->has_velocity || (src != NULL && a->has_forward_speed)) { e->vx = vx; e->vy = vy; }
    // Com forward_*, a criada nasce virada para o mesmo lado do "at".
    if (src != NULL && (a->has_forward_speed || a->has_forward_offset)) e->rotation = src->rotation;
    if (a->has_lifetime) e->lifetime = lifetime;
    e->outside = outside_sides(e, s);
}

// A outra entidade da colisão, se `t` é uma das duas; senão NULL.
static const Entity *collision_partner(const World *w, const Entity *t, const EventContext *ctx) {
    if (ctx->a < 0 || ctx->b < 0) return NULL;
    if (t == &w->entities[ctx->a]) return &w->entities[ctx->b];
    if (t == &w->entities[ctx->b]) return &w->entities[ctx->a];
    return NULL;
}

// reflect: inverte a velocidade no eixo. Em colisão, também empurra o alvo
// para fora da caixa do outro e faz a velocidade apontar para longe dele
// (assim não "gruda" se continuar sobreposto no passo seguinte).
// "auto" escolhe o eixo de menor sobreposição (o lado por onde bateu).
// "angle_from_offset": a nova direção depende de onde bateu na caixa do
// outro: no centro sai reto, na ponta sai inclinada até o ângulo máximo.
static void do_reflect(World *w, Entity *t, const RuleAction *a, const EventContext *ctx) {
    const Entity *other = collision_partner(w, t, ctx);
    int axis = a->axis;
    if (other == NULL) {
        // Sem a outra entidade, "auto" não tem como escolher; o validador
        // só deixa "auto" com "a"/"b" em colisão, então isto é só cautela.
        if (axis == AXIS_AUTO) axis = AXIS_Y;
        if (axis == AXIS_X) t->vx = -t->vx;
        else t->vy = -t->vy;
        return;
    }
    float half_x = (t->box_w + other->box_w) / 2, half_y = (t->box_h + other->box_h) / 2;
    float over_x = half_x - fabsf(t->x - other->x);
    float over_y = half_y - fabsf(t->y - other->y);
    if (axis == AXIS_AUTO) axis = over_x < over_y ? AXIS_X : AXIS_Y;

    float *pos = axis == AXIS_X ? &t->x : &t->y;
    float *vel = axis == AXIS_X ? &t->vx : &t->vy;
    float opos = axis == AXIS_X ? other->x : other->y;
    float overlap = axis == AXIS_X ? over_x : over_y;
    float dir = *pos >= opos ? 1.0f : -1.0f;
    if (overlap > 0) *pos += dir * overlap;
    *vel = dir * fabsf(*vel);

    if (a->max_angle > 0) {
        // Deslocamento no outro eixo, de -1 (uma ponta) a 1 (a outra).
        float off = axis == AXIS_X ? (t->y - other->y) / half_y : (t->x - other->x) / half_x;
        if (off < -1) off = -1;
        if (off > 1) off = 1;
        double speed = sqrt((double)t->vx * t->vx + (double)t->vy * t->vy);
        double ang = off * a->max_angle * PI / 180.0;
        float along = (float)(speed * det_cos(ang)) * dir;  // para longe do outro
        float side = (float)(speed * det_sin(ang));
        if (axis == AXIS_X) { t->vx = along; t->vy = side; }
        else { t->vy = along; t->vx = side; }
    }
}

static void start_timer(World *w, Entity *t, int timer, int ticks) {
    for (int k = 0; k < t->timer_count; k++) {
        if (t->timers[k].name == timer) { t->timers[k].left = ticks; return; }  // reinicia
    }
    if (t->timer_count >= MAX_ENTITY_TIMERS) {
        if (w->dropped_timers++ == 0) w->first_timer_drop_tick = w->total_ticks;
        return;
    }
    t->timers[t->timer_count].name = timer;
    t->timers[t->timer_count].left = ticks;
    t->timer_count++;
}

// add_velocity_forward: soma `speed` na direção da rotação; com
// "max_speed", a rapidez final não passa do limite (mantém a direção).
static void thrust(World *w, Entity *t, const RuleAction *a, const EventContext *ctx) {
    double fx, fy;
    forward_dir(t->rotation, &fx, &fy);
    double sp = eval(w, &a->forward_speed, ctx);
    double vx = t->vx + fx * sp, vy = t->vy + fy * sp;
    if (a->has_max_speed) {
        double max = eval(w, &a->max_speed, ctx);
        double len = sqrt(vx * vx + vy * vy);  // sqrt é exata no IEEE: igual em todo lugar
        if (max < 0) max = 0;
        if (len > max && len > 0) {
            vx = vx * (max / len);
            vy = vy * (max / len);
        }
    }
    t->vx = (float)clamp_limit(vx, NUMBER_LIMIT);
    t->vy = (float)clamp_limit(vy, NUMBER_LIMIT);
}

static void run_action(World *w, const Scene *s, const RuleAction *a, EventContext *ctx) {
    // Não é reentrante (uma ação não chama outra), então um buffer só basta.
    static Entity *targets[MAX_WORLD_ENTITIES];
    int n = 0;
    switch (a->kind) {
    case DO_ADD_VAR:
        w->vars[a->var] = clamp_limit(w->vars[a->var] + eval(w, &a->value, ctx), VAR_LIMIT);
        return;
    case DO_SET_VAR: w->vars[a->var] = clamp_limit(eval(w, &a->value, ctx), VAR_LIMIT); return;
    case DO_RESTART: w->restart = true; return;
    case DO_SET_STATE: w->next_state = a->state; return;
    case DO_SPAWN:
        if (a->has_free_cell) {
            float x, y;
            if (free_cell_pos(w, &a->free_cell, NULL, &x, &y)) do_spawn(w, s, a, NULL, x, y, ctx);
            else ctx->spawned = -1;  // grade cheia: não cria nada
            return;
        }
        if (!a->has_at) {
            float x = eval_coord(w, &a->pos[0], ctx);
            float y = eval_coord(w, &a->pos[1], ctx);
            do_spawn(w, s, a, NULL, x, y, ctx);
            return;
        }
        // "at": uma entidade nova em cada alvo (com {"tag"}, várias).
        n = resolve(w, &a->target, ctx, targets);
        for (int i = 0; i < n; i++) do_spawn(w, s, a, targets[i], targets[i]->x, targets[i]->y, ctx);
        return;
    default:
        break;
    }
    // Ações com alvo: a mesma coisa em cada entidade do alvo. Valores com
    // sorteio são sorteados de novo para cada uma (x antes de y).
    n = resolve(w, &a->target, ctx, targets);
    for (int i = 0; i < n; i++) {
        Entity *t = targets[i];
        switch (a->kind) {
        case DO_DESTROY: t->dead = true; break;
        case DO_HIDE: t->visible = false; break;
        case DO_SHOW: t->visible = true; break;
        case DO_SET_POSITION:
            if (a->has_free_cell) {
                // Grade cheia: fica onde está.
                free_cell_pos(w, &a->free_cell, t, &t->x, &t->y);
                break;
            }
            t->x = eval_coord(w, &a->pos[0], ctx);
            t->y = eval_coord(w, &a->pos[1], ctx);
            break;
        case DO_MOVE:
            t->x = (float)clamp_limit(t->x + eval(w, &a->pos[0], ctx), NUMBER_LIMIT);
            t->y = (float)clamp_limit(t->y + eval(w, &a->pos[1], ctx), NUMBER_LIMIT);
            break;
        case DO_SET_VELOCITY:
            // Só os eixos pedidos ("x"/"y" separados); o par muda os dois.
            if (a->axis_on[0]) t->vx = eval_coord(w, &a->pos[0], ctx);
            if (a->axis_on[1]) t->vy = eval_coord(w, &a->pos[1], ctx);
            break;
        case DO_ADD_VELOCITY:
            if (a->axis_on[0]) t->vx = (float)clamp_limit(t->vx + eval(w, &a->pos[0], ctx), NUMBER_LIMIT);
            if (a->axis_on[1]) t->vy = (float)clamp_limit(t->vy + eval(w, &a->pos[1], ctx), NUMBER_LIMIT);
            break;
        case DO_ROTATE: t->rotation = wrap_degrees(t->rotation + eval(w, &a->value, ctx)); break;
        case DO_SET_ROTATION: t->rotation = wrap_degrees(eval(w, &a->value, ctx)); break;
        case DO_ADD_VELOCITY_FORWARD: thrust(w, t, a, ctx); break;
        case DO_REFLECT: do_reflect(w, t, a, ctx); break;
        case DO_RANDOM_VELOCITY:
            t->vx = (float)rng_range(&w->rng, a->range_x[0], a->range_x[1]);
            t->vy = (float)rng_range(&w->rng, a->range_y[0], a->range_y[1]);
            break;
        case DO_START_TIMER: start_timer(w, t, a->timer, eval_ticks(w, &a->value, ctx)); break;
        default: break;
        }
    }
}

static bool condition_holds(World *w, const Condition *c, const EventContext *ctx) {
    double v = 0;
    switch (c->kind) {
    case COND_STATE: return w->state == c->ref;
    case COND_ACTION_HELD: return is_held(w->held, c->ref);
    case COND_ON_GROUND: {
        const Entity *e = resolve_one(w, &c->target, ctx);
        return e != NULL && e->on_ground;
    }
    case COND_VAR: v = w->vars[c->ref]; break;
    case COND_COUNT: v = (double)count_tag(w, c->ref); break;
    case COND_PROP: v = read_prop(w, c->prop, &c->target, ctx); break;
    }
    double x = eval(w, &c->value, ctx);
    switch (c->op) {
    case CMP_EQ: return v == x;
    case CMP_NE: return v != x;
    case CMP_LT: return v < x;
    case CMP_LTE: return v <= x;
    case CMP_GT: return v > x;
    case CMP_GTE: return v >= x;
    }
    return false;
}

// Dispara a regra: confere as condições (no momento do disparo) e roda as ações em ordem.
static void fire(World *w, const Scene *s, const Rule *r, int a, int b, int self) {
    EventContext ctx = {a, b, self, -1};
    for (int i = 0; i < r->condition_count; i++) {
        if (!condition_holds(w, &r->conditions[i], &ctx)) return;
    }
    for (int i = 0; i < r->action_count; i++) run_action(w, s, &r->actions[i], &ctx);
}

static void run_rule(World *w, const Scene *s, const Rule *r, uint32_t pressed) {
    if (r->active_in != 0 && !((r->active_in >> w->state) & 1u)) return;
    const RuleEvent *ev = &r->when;
    switch (ev->kind) {
    case EVENT_START:
        if (w->tick == 1) fire(w, s, r, -1, -1, -1);
        break;
    case EVENT_ENTERS_STATE:
        if (w->state_tick == 1 && w->state == ev->state) fire(w, s, r, -1, -1, -1);
        break;
    case EVENT_EVERY_TICKS:
        // "since_state": conta desde a entrada no estado atual.
        if ((ev->since_state ? w->state_tick : w->tick) % ev->every == 0) fire(w, s, r, -1, -1, -1);
        break;
    case EVENT_ACTION_PRESSED:
        if (is_held(pressed, ev->action)) fire(w, s, r, -1, -1, -1);
        break;
    case EVENT_ACTION_HELD:
        if (is_held(w->held, ev->action)) fire(w, s, r, -1, -1, -1);
        break;
    case EVENT_EXITS_WINDOW:
        // w->count não muda aqui: spawns vão para w->pending.
        for (int i = 0; i < w->count; i++) {
            const Entity *e = &w->entities[i];
            if (alive(w, e) && has_tag(e, ev->tag) && (e->just_left & ev->sides)) fire(w, s, r, -1, -1, i);
        }
        break;
    case EVENT_TIMER:
        for (int i = 0; i < w->count; i++) {
            const Entity *e = &w->entities[i];
            if (alive(w, e) && ((e->timers_fired >> ev->timer) & 1u)) fire(w, s, r, -1, -1, i);
        }
        break;
    case EVENT_COLLISION:
        // Cada par (a com tag_a, b com tag_b, a != b) uma vez. Com a mesma
        // tag dos dois lados, só os pares a antes de b, para não repetir.
        for (int i = 0; i < w->count; i++) {
            for (int j = ev->tag_a == ev->tag_b ? i + 1 : 0; j < w->count; j++) {
                const Entity *a = &w->entities[i], *b = &w->entities[j];
                if (!alive(w, a)) break;
                if (i == j || !alive(w, b) || !a->has_collider || !b->has_collider) continue;
                if (!has_tag(a, ev->tag_a) || !has_tag(b, ev->tag_b) || !overlaps(a, b)) continue;
                fire(w, s, r, i, j, -1);
            }
        }
        break;
    }
}

// ---------------------------------------------------------------------------
// Passo
// ---------------------------------------------------------------------------

static bool behavior_on(const World *w, const Behavior *b) {
    return b->active_in == 0 || ((b->active_in >> w->state) & 1u);
}

static void control_behaviors(const World *w, Entity *e, uint32_t held, float dt) {
    for (int k = 0; k < e->behavior_count; k++) {
        const Behavior *b = &e->behaviors[k];
        if (!behavior_on(w, b)) continue;
        if (b->kind == BEHAVIOR_AXIS_MOVE) {
            // Só mexe no eixo que tem alguma ação configurada.
            if (b->left >= 0 || b->right >= 0)
                e->vx = (float)(is_held(held, b->right) - is_held(held, b->left)) * b->speed;
            if (b->up >= 0 || b->down >= 0)
                e->vy = (float)(is_held(held, b->down) - is_held(held, b->up)) * b->speed;
        } else if (b->kind == BEHAVIOR_V1_INPUT) {
            // "input" da versão 1: desloca direto, sem mexer na velocidade.
            // Ações 0..3 das cenas v1: left, right, up, down.
            float dx = (float)(is_held(held, 1) - is_held(held, 0));
            float dy = (float)(is_held(held, 3) - is_held(held, 2));
            e->x += dx * b->speed * dt;
            e->y += dy * b->speed * dt;
        }
    }
}

static void border_behaviors(const World *w, Entity *e, const Scene *s) {
    float hw, hh, r[4];
    half_size(e, &hw, &hh);
    border_rect(s, e, r);  // a janela, ou o mundo ("bounds") com câmera
    float L = r[0], T = r[1], R = r[2], B = r[3];
    float W = R - L, H = B - T;
    for (int k = 0; k < e->behavior_count; k++) {
        const Behavior *b = &e->behaviors[k];
        if (!behavior_on(w, b)) continue;
        if (b->kind == BEHAVIOR_AXIS_MOVE && b->clamp) {
            // Só nos eixos que o axis_move controla: um personagem que anda
            // para os lados ainda pode cair por baixo (gravidade).
            bool cx = b->left >= 0 || b->right >= 0, cy = b->up >= 0 || b->down >= 0;
            if (cx && e->x < L + hw) e->x = L + hw;
            if (cx && e->x > R - hw) e->x = R - hw;
            if (cy && e->y < T + hh) e->y = T + hh;
            if (cy && e->y > B - hh) e->y = B - hh;
        } else if (b->kind == BEHAVIOR_BOUNCE_WINDOW) {
            if ((b->sides & SIDE_LEFT) && e->x - hw < L) { e->x = L + hw; e->vx = fabsf(e->vx); }
            if ((b->sides & SIDE_RIGHT) && e->x + hw > R) { e->x = R - hw; e->vx = -fabsf(e->vx); }
            if ((b->sides & SIDE_TOP) && e->y - hh < T) { e->y = T + hh; e->vy = fabsf(e->vy); }
            if ((b->sides & SIDE_BOTTOM) && e->y + hh > B) { e->y = B - hh; e->vy = -fabsf(e->vy); }
        } else if (b->kind == BEHAVIOR_WRAP_WINDOW) {
            // Só reaparece do outro lado depois de sair por inteiro.
            if (e->x + hw < L) e->x += W + 2 * hw;
            else if (e->x - hw > R) e->x -= W + 2 * hw;
            if (e->y + hh < T) e->y += H + 2 * hh;
            else if (e->y - hh > B) e->y -= H + 2 * hh;
        }
    }
    // "Saiu da janela" = passou a estar totalmente fora por um lado neste passo.
    unsigned now = outside_sides(e, s);
    e->just_left = now & ~e->outside;
    e->outside = now;
    for (int k = 0; k < e->behavior_count; k++) {
        const Behavior *b = &e->behaviors[k];
        if (b->kind == BEHAVIOR_DESTROY_OFFSCREEN && behavior_on(w, b) && e->just_left) e->dead = true;
    }
}

// ---------------------------------------------------------------------------
// Física de plataforma ("body" + collider "solid")
// ---------------------------------------------------------------------------

// Folga para "encostado" não contar como sobreposto: depois de resolvida,
// a caixa fica exatamente encostada no sólido, e o arredondamento do float
// poderia deixá-la um fio "dentro" dele.
#define SOLID_EPS 0.001f

// Sólido que bloqueia corpos: collider "solid", sem "body", ativo e não destruído.
static bool blocks(const World *w, const Entity *o) {
    return o->solid && o->has_collider && !o->has_body && !o->dead && world_entity_active(w, o);
}

// Depois de andar num eixo, tira o corpo de dentro dos sólidos nesse eixo:
// para o lado de onde veio (pelo sinal da velocidade) e zera só a
// velocidade desse eixo. Batendo em cima de um sólido (eixo y, descendo),
// a entidade fica "no chão" (on_ground) neste passo.
static void solve_axis(World *w, Entity *e, int axis) {
    for (int j = 0; j < w->count; j++) {
        const Entity *o = &w->entities[j];
        if (o == e || !blocks(w, o)) continue;
        float half_x = (e->box_w + o->box_w) / 2, half_y = (e->box_h + o->box_h) / 2;
        if (fabsf(e->x - o->x) >= half_x - SOLID_EPS || fabsf(e->y - o->y) >= half_y - SOLID_EPS)
            continue;
        if (axis == AXIS_X) {
            bool from_left = e->vx > 0 || (e->vx == 0 && e->x < o->x);
            e->x = from_left ? o->x - half_x : o->x + half_x;
            e->vx = 0;
        } else {
            bool from_above = e->vy > 0 || (e->vy == 0 && e->y < o->y);
            e->y = from_above ? o->y - half_y : o->y + half_y;
            if (from_above) e->on_ground = true;
            e->vy = 0;
        }
    }
}

// Movimento de um corpo: gravidade em vy; anda em x e resolve; anda em y e
// resolve. Um eixo de cada vez, para bater de lado não parar a queda e
// cair no chão não parar o andar.
static void move_body(World *w, Entity *e, float dt) {
    e->on_ground = false;
    e->vy = (float)clamp_limit(e->vy + e->gravity * dt, NUMBER_LIMIT);
    e->x += e->vx * dt;
    solve_axis(w, e, AXIS_X);
    e->y += e->vy * dt;
    solve_axis(w, e, AXIS_Y);
}

// lifetime e timers: contam um passo. lifetime chegando a 0 destrói; timer
// chegando a 0 sai da lista e marca o evento {"timer": nome} deste passo.
static void count_down(Entity *e) {
    if (e->lifetime > 0 && --e->lifetime == 0) e->dead = true;
    int kept = 0;
    for (int k = 0; k < e->timer_count; k++) {
        if (--e->timers[k].left <= 0) e->timers_fired |= 1u << e->timers[k].name;
        else e->timers[kept++] = e->timers[k];
    }
    e->timer_count = kept;
}

void world_step(World *w, const Scene *s, uint32_t held, float dt) {
    w->tick++;
    w->total_ticks++;
    w->state_tick++;

    // 1. Entrada: "pressed" = apertada agora e solta no passo anterior.
    uint32_t pressed = held & ~w->held_prev;
    w->held_prev = held;
    w->held = held;

    // 2-4. Comportamentos, movimento, lifetime e timers, entidade por
    //      entidade, em ordem de criação. Entidade inativa no estado atual
    //      fica parada (nem conta lifetime/timers); "frozen_in" também.
    //      Presa ("attach_to") não anda sozinha: copia a posição da outra.
    for (int i = 0; i < w->count; i++) {
        Entity *e = &w->entities[i];
        e->timers_fired = 0;
        e->just_left = 0;
        if (!world_entity_active(w, e) || world_entity_frozen(w, e)) continue;
        control_behaviors(w, e, held, dt);
        if (e->has_body) {
            move_body(w, e, dt);
        } else if (!e->has_attach) {
            e->x += e->vx * dt;
            e->y += e->vy * dt;
        }
        border_behaviors(w, e, s);
        count_down(e);
    }
    update_attachments(w, true);

    // 5. Regras.
    for (int r = 0; r < s->rule_count; r++) run_rule(w, s, &s->rules[r], pressed);

    // 6. Fim do passo.
    int next_state = w->next_state;
    if (w->restart) world_reset(w, s);  // o gerador aleatório NÃO volta ao início
    else {
        // Presa a uma entidade destruída some junto com ela.
        for (int i = 0; i < w->count; i++) {
            Entity *e = &w->entities[i];
            if (!e->has_attach || e->dead) continue;
            int p = find_live(w, e->attach);
            if (p < 0) e->dead = true;
        }
        int kept = 0;
        for (int i = 0; i < w->count; i++) {
            if (!w->entities[i].dead) w->entities[kept++] = w->entities[i];
        }
        w->count = kept;
        // Criadas e destruídas no mesmo passo (destroy "spawned") nem entram.
        for (int i = 0; i < w->pending_count; i++) {
            if (!w->pending[i].dead) w->entities[w->count++] = w->pending[i];
        }
        w->pending_count = 0;
    }
    // set_state vale depois do restart: [restart, set_state "jogo"] reinicia
    // a cena já no estado "jogo". Mudar para o estado atual não faz nada.
    w->next_state = -1;
    if (next_state >= 0 && next_state != w->state) {
        w->state = next_state;
        w->state_tick = 0;
    }
    update_attachments(w, false);
    update_camera(w, s);
}

// ---------------------------------------------------------------------------
// Texto e estado
// ---------------------------------------------------------------------------

void world_text(const World *w, const Scene *s, const Entity *e, char *out, size_t size) {
    size_t len = 0;
    out[0] = '\0';
    for (const char *c = e->text; *c && len + 1 < size; c++) {
        const char *close = *c == '{' ? strchr(c, '}') : NULL;
        if (close == NULL) {
            out[len++] = *c;
            out[len] = '\0';
            continue;
        }
        // {nome}: o validador já garantiu que a variável existe.
        char name[MAX_NAME], num[32];
        snprintf(name, sizeof name, "%.*s", (int)(close - c - 1), c + 1);
        int v = scene_find_var(s, name);
        format_number(v >= 0 ? w->vars[v] : 0, num, sizeof num);
        snprintf(out + len, size - len, "%s", num);
        len = strlen(out);
        c = close;
    }
}

static void write_color(FILE *f, SceneColor c) {
    fprintf(f, "[%d,%d,%d,%d]", c.r, c.g, c.b, c.a);
}

static const char *behavior_name(BehaviorKind k) {
    switch (k) {
    case BEHAVIOR_AXIS_MOVE: return "axis_move";
    case BEHAVIOR_BOUNCE_WINDOW: return "bounce_window";
    case BEHAVIOR_WRAP_WINDOW: return "wrap_window";
    case BEHAVIOR_DESTROY_OFFSCREEN: return "destroy_offscreen";
    case BEHAVIOR_V1_INPUT: return "input";
    }
    return "?";
}

// %.9g: 9 algarismos garantem que o float volta ao mesmo valor exato;
// %.17g faz o mesmo para double (variáveis).
static void write_entity(FILE *f, const World *w, const Scene *s, const Entity *e) {
    fputs("{\"id\":", f);
    json_write_string(f, e->id);
    if (e->prefab[0]) {
        fputs(",\"prefab\":", f);
        json_write_string(f, e->prefab);
    }
    fprintf(f, ",\"position\":[%.9g,%.9g],\"velocity\":[%.9g,%.9g],\"layer\":%d,\"tags\":[",
            (double)e->x, (double)e->y, (double)e->vx, (double)e->vy, e->layer);
    int n = 0;
    for (int t = 0; t < s->tag_count; t++) {
        if (!has_tag(e, t)) continue;
        if (n++) fputc(',', f);
        json_write_string(f, s->tags[t]);
    }
    fputc(']', f);
    if (e->shape == SHAPE_RECT) {
        fprintf(f, ",\"shape\":{\"rect\":[%.9g,%.9g],\"color\":", (double)e->shape_w, (double)e->shape_h);
        write_color(f, e->shape_color);
        fputc('}', f);
    } else if (e->shape == SHAPE_TRIANGLE) {
        fprintf(f, ",\"shape\":{\"triangle\":[%.9g,%.9g],\"color\":", (double)e->shape_w, (double)e->shape_h);
        write_color(f, e->shape_color);
        fputc('}', f);
    } else if (e->shape == SHAPE_CIRCLE) {
        fprintf(f, ",\"shape\":{\"circle\":%.9g,\"color\":", (double)e->radius);
        write_color(f, e->shape_color);
        fputc('}', f);
    }
    if (e->has_sprite) {
        fputs(",\"sprite\":{\"image\":", f);
        json_write_string(f, s->sprites[e->sprite].name);
        fprintf(f, ",\"scale\":%.9g,\"rotation\":%.9g,\"tint\":", (double)e->scale, (double)e->sprite_rotation);
        write_color(f, e->tint);
        fputc('}', f);
    }
    if (e->has_text) {
        char text[MAX_TEXT * 4];
        world_text(w, s, e, text, sizeof text);
        fputs(",\"text\":{\"value\":", f);
        json_write_string(f, text);
        fprintf(f, ",\"size\":%d,\"color\":", e->text_size);
        write_color(f, e->text_color);
        fputc('}', f);
    }
    if (e->has_collider)
        fprintf(f, ",\"collider\":{\"box\":[%.9g,%.9g]%s}", (double)e->box_w, (double)e->box_h,
                e->solid ? ",\"solid\":true" : "");
    // Componentes novos só aparecem quando diferem do padrão.
    if (e->rotation != 0) fprintf(f, ",\"rotation\":%.9g", (double)e->rotation);
    if (e->has_body)
        fprintf(f, ",\"body\":{\"gravity\":%.9g},\"on_ground\":%s", (double)e->gravity,
                e->on_ground ? "true" : "false");
    if (e->screen_space) fputs(",\"screen_space\":true", f);
    if (e->has_attach) {
        fputs(",\"attach_to\":", f);
        json_write_string(f, e->attach);
    }
    if (world_entity_frozen(w, e)) fputs(",\"frozen\":true", f);
    if (e->lifetime > 0) fprintf(f, ",\"lifetime\":%d", e->lifetime);
    if (e->timer_count > 0) {
        fputs(",\"timers\":{", f);
        for (int k = 0; k < e->timer_count; k++) {
            if (k) fputc(',', f);
            json_write_string(f, s->timers[e->timers[k].name]);
            fprintf(f, ":%d", e->timers[k].left);
        }
        fputc('}', f);
    }
    if (!e->visible) fputs(",\"visible\":false", f);
    if (!world_entity_active(w, e)) fputs(",\"active\":false", f);
    if (e->behavior_count > 0) {
        fputs(",\"behaviors\":[", f);
        for (int k = 0; k < e->behavior_count; k++) {
            if (k) fputc(',', f);
            json_write_string(f, behavior_name(e->behaviors[k].kind));
        }
        fputc(']', f);
    }
    fputc('}', f);
}

void world_dump(const World *w, const Scene *s, FILE *f) {
    fprintf(f, "{\"format\":\"engine-state\",\"version\":2,\"tick\":%lld,\"time\":%.9g,"
            "\"scene_tick\":%lld,", w->total_ticks, (double)w->total_ticks / s->tick_rate, w->tick);
    // O estado do jogo só aparece em cenas que declaram "states".
    if (s->state_count > 0) {
        fputs("\"state\":", f);
        json_write_string(f, s->states[w->state]);
        fprintf(f, ",\"state_tick\":%lld,", w->state_tick);
    }
    if (s->has_camera) fprintf(f, "\"camera\":[%.9g,%.9g],", (double)w->cam_x, (double)w->cam_y);
    fputs("\"vars\":{", f);
    for (int i = 0; i < s->var_count; i++) {
        if (i) fputc(',', f);
        json_write_string(f, s->vars[i].name);
        fprintf(f, ":%.17g", w->vars[i]);
    }
    fputs("},\"entities\":[", f);
    for (int i = 0; i < w->count; i++) {
        fputs(i ? ",\n  " : "\n  ", f);
        write_entity(f, w, s, &w->entities[i]);
    }
    fputs("\n],\"runtime_errors\":[", f);
    if (w->dropped_spawns > 0) {
        fprintf(f, "{\"code\":\"too_many\",\"tick\":%lld,\"count\":%lld,\"message\":"
                "\"spawn ignorado: limite de %d entidades vivas atingido\"}",
                w->first_drop_tick, w->dropped_spawns, MAX_WORLD_ENTITIES);
    }
    if (w->dropped_timers > 0) {
        if (w->dropped_spawns > 0) fputc(',', f);
        fprintf(f, "{\"code\":\"too_many\",\"tick\":%lld,\"count\":%lld,\"message\":"
                "\"start_timer ignorado: a entidade já tem %d timers rodando\"}",
                w->first_timer_drop_tick, w->dropped_timers, MAX_ENTITY_TIMERS);
    }
    fputs("]}\n", f);
}

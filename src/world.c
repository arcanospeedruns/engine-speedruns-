// world.c — passo da simulação (ver world.h).
//
// Ordem de um passo (a mesma documentada em docs/formato-cena.md):
//   1. entrada: quais ações estão apertadas e quais foram apertadas agora
//   2. comportamentos de controle: axis_move define a velocidade
//   3. movimento: posição += velocidade * dt
//   4. comportamentos de borda: clamp_to_window, bounce_window, wrap_window;
//      depois marca quem saiu da janela; destroy_offscreen
//   5. regras, na ordem da lista; dentro de cada regra, entidades em ordem
//      de criação
//   6. fim do passo: remove as destruídas, acrescenta as criadas por spawn
//      (na ordem em que foram pedidas) e aplica o restart, se pedido
// Entidade marcada para destruir não dispara mais eventos no mesmo passo.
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

// Bordas pelas quais a entidade está TOTALMENTE fora da janela.
static unsigned outside_sides(const Entity *e, const Scene *s) {
    float hw, hh;
    half_size(e, &hw, &hh);
    unsigned out = 0;
    if (e->x + hw < 0) out |= SIDE_LEFT;
    if (e->x - hw > (float)s->width) out |= SIDE_RIGHT;
    if (e->y + hh < 0) out |= SIDE_TOP;
    if (e->y - hh > (float)s->height) out |= SIDE_BOTTOM;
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
// (-ffp-contract=off). Só é usada com |x| <= 89 graus, onde 10 termos dão
// erro menor que 1e-15.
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

// Calcula um valor (ver Value em scene.h). Sorteios avançam o gerador.
static double eval(World *w, const Value *v) {
    double base = 0;
    switch (v->kind) {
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

static float eval_coord(World *w, const Value *v) { return (float)clamp_limit(eval(w, v), NUMBER_LIMIT); }

// Passos de lifetime/timer: arredondado para baixo, no mínimo 1.
static int eval_ticks(World *w, const Value *v) {
    double t = floor(clamp_limit(eval(w, v), 10000000));
    return t < 1 ? 1 : (int)t;
}

// Alvos de uma ação. Um alvo pode ser várias entidades ({"tag": ...});
// `out` recebe ponteiros e a função devolve quantas são.
static int resolve(World *w, const Target *t, const EventContext *ctx, Entity **out) {
    int i = -1;
    switch (t->kind) {
    case TARGET_A: i = ctx->a; break;
    case TARGET_B: i = ctx->b; break;
    case TARGET_SELF: i = ctx->self; break;
    case TARGET_SPAWNED:
        // A recém-criada ainda está em w->pending (entra no fim do passo).
        if (ctx->spawned < 0 || w->pending[ctx->spawned].dead) return 0;
        out[0] = &w->pending[ctx->spawned];
        return 1;
    case TARGET_ID:
        // Por id: só entidades vivas. Se já foi destruída, a ação não faz nada.
        for (int j = 0; j < w->count; j++) {
            if (!w->entities[j].dead && strcmp(w->entities[j].id, t->id) == 0) { i = j; break; }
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
    if (i < 0 || w->entities[i].dead) return 0;
    out[0] = &w->entities[i];
    return 1;
}

static void do_spawn(World *w, const Scene *s, const RuleAction *a, float x, float y,
                     EventContext *ctx) {
    x += eval_coord(w, &a->offset[0]);
    y += eval_coord(w, &a->offset[1]);
    if (a->has_random) {
        // Sorteia sempre x e depois y: a ordem faz parte do determinismo.
        x += (float)rng_range(&w->rng, a->range_x[0], a->range_x[1]);
        y += (float)rng_range(&w->rng, a->range_y[0], a->range_y[1]);
    }
    float vx = 0, vy = 0;
    if (a->has_velocity) {
        vx = eval_coord(w, &a->vel[0]);
        vy = eval_coord(w, &a->vel[1]);
    }
    int lifetime = a->has_lifetime ? eval_ticks(w, &a->lifetime) : 0;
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
    if (a->has_velocity) { e->vx = vx; e->vy = vy; }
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
        double ang = off * a->max_angle * 3.14159265358979323846 / 180.0;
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

static void run_action(World *w, const Scene *s, const RuleAction *a, EventContext *ctx) {
    // Não é reentrante (uma ação não chama outra), então um buffer só basta.
    static Entity *targets[MAX_WORLD_ENTITIES];
    int n = 0;
    switch (a->kind) {
    case DO_ADD_VAR:
        w->vars[a->var] = clamp_limit(w->vars[a->var] + eval(w, &a->value), VAR_LIMIT);
        return;
    case DO_SET_VAR: w->vars[a->var] = clamp_limit(eval(w, &a->value), VAR_LIMIT); return;
    case DO_RESTART: w->restart = true; return;
    case DO_SET_STATE: w->next_state = a->state; return;
    case DO_SPAWN:
        if (!a->has_at) {
            float x = eval_coord(w, &a->pos[0]);
            float y = eval_coord(w, &a->pos[1]);
            do_spawn(w, s, a, x, y, ctx);
            return;
        }
        // "at": uma entidade nova em cada alvo (com {"tag"}, várias).
        n = resolve(w, &a->target, ctx, targets);
        for (int i = 0; i < n; i++) do_spawn(w, s, a, targets[i]->x, targets[i]->y, ctx);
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
            t->x = eval_coord(w, &a->pos[0]);
            t->y = eval_coord(w, &a->pos[1]);
            break;
        case DO_MOVE:
            t->x = (float)clamp_limit(t->x + eval(w, &a->pos[0]), NUMBER_LIMIT);
            t->y = (float)clamp_limit(t->y + eval(w, &a->pos[1]), NUMBER_LIMIT);
            break;
        case DO_SET_VELOCITY:
            t->vx = eval_coord(w, &a->pos[0]);
            t->vy = eval_coord(w, &a->pos[1]);
            break;
        case DO_ADD_VELOCITY:
            t->vx = (float)clamp_limit(t->vx + eval(w, &a->pos[0]), NUMBER_LIMIT);
            t->vy = (float)clamp_limit(t->vy + eval(w, &a->pos[1]), NUMBER_LIMIT);
            break;
        case DO_REFLECT: do_reflect(w, t, a, ctx); break;
        case DO_RANDOM_VELOCITY:
            t->vx = (float)rng_range(&w->rng, a->range_x[0], a->range_x[1]);
            t->vy = (float)rng_range(&w->rng, a->range_y[0], a->range_y[1]);
            break;
        case DO_START_TIMER: start_timer(w, t, a->timer, eval_ticks(w, &a->value)); break;
        default: break;
        }
    }
}

static bool condition_holds(World *w, const Condition *c) {
    if (c->kind == COND_STATE) return w->state == c->ref;
    double v = c->kind == COND_VAR ? w->vars[c->ref] : (double)count_tag(w, c->ref);
    double x = eval(w, &c->value);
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
    for (int i = 0; i < r->condition_count; i++) {
        if (!condition_holds(w, &r->conditions[i])) return;
    }
    EventContext ctx = {a, b, self, -1};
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
        if (w->tick % ev->every == 0) fire(w, s, r, -1, -1, -1);
        break;
    case EVENT_ACTION_PRESSED:
        if (is_held(pressed, ev->action)) fire(w, s, r, -1, -1, -1);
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
    float hw, hh;
    half_size(e, &hw, &hh);
    float W = (float)s->width, H = (float)s->height;
    for (int k = 0; k < e->behavior_count; k++) {
        const Behavior *b = &e->behaviors[k];
        if (!behavior_on(w, b)) continue;
        if (b->kind == BEHAVIOR_AXIS_MOVE && b->clamp) {
            if (e->x < hw) e->x = hw;
            if (e->x > W - hw) e->x = W - hw;
            if (e->y < hh) e->y = hh;
            if (e->y > H - hh) e->y = H - hh;
        } else if (b->kind == BEHAVIOR_BOUNCE_WINDOW) {
            if ((b->sides & SIDE_LEFT) && e->x - hw < 0) { e->x = hw; e->vx = fabsf(e->vx); }
            if ((b->sides & SIDE_RIGHT) && e->x + hw > W) { e->x = W - hw; e->vx = -fabsf(e->vx); }
            if ((b->sides & SIDE_TOP) && e->y - hh < 0) { e->y = hh; e->vy = fabsf(e->vy); }
            if ((b->sides & SIDE_BOTTOM) && e->y + hh > H) { e->y = H - hh; e->vy = -fabsf(e->vy); }
        } else if (b->kind == BEHAVIOR_WRAP_WINDOW) {
            // Só reaparece do outro lado depois de sair por inteiro.
            if (e->x + hw < 0) e->x += W + 2 * hw;
            else if (e->x - hw > W) e->x -= W + 2 * hw;
            if (e->y + hh < 0) e->y += H + 2 * hh;
            else if (e->y - hh > H) e->y -= H + 2 * hh;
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

    // 2-4. Comportamentos, movimento, lifetime e timers, entidade por
    //      entidade, em ordem de criação. Entidade inativa no estado atual
    //      fica parada (nem conta lifetime/timers).
    for (int i = 0; i < w->count; i++) {
        Entity *e = &w->entities[i];
        e->timers_fired = 0;
        e->just_left = 0;
        if (!world_entity_active(w, e)) continue;
        control_behaviors(w, e, held, dt);
        e->x += e->vx * dt;
        e->y += e->vy * dt;
        border_behaviors(w, e, s);
        count_down(e);
    }

    // 5. Regras.
    for (int r = 0; r < s->rule_count; r++) run_rule(w, s, &s->rules[r], pressed);

    // 6. Fim do passo.
    int next_state = w->next_state;
    if (w->restart) world_reset(w, s);  // o gerador aleatório NÃO volta ao início
    else {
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
    } else if (e->shape == SHAPE_CIRCLE) {
        fprintf(f, ",\"shape\":{\"circle\":%.9g,\"color\":", (double)e->radius);
        write_color(f, e->shape_color);
        fputc('}', f);
    }
    if (e->has_sprite) {
        fputs(",\"sprite\":{\"image\":", f);
        json_write_string(f, s->sprites[e->sprite].name);
        fprintf(f, ",\"scale\":%.9g,\"rotation\":%.9g,\"tint\":", (double)e->scale, (double)e->rotation);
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
        fprintf(f, ",\"collider\":{\"box\":[%.9g,%.9g]}", (double)e->box_w, (double)e->box_h);
    // Componentes novos só aparecem quando diferem do padrão.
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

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
}

void world_init(World *w, const Scene *s) {
    memset(w, 0, sizeof *w);
    w->rng = s->seed;
    world_reset(w, s);
}

// ---------------------------------------------------------------------------
// Regras
// ---------------------------------------------------------------------------

// Entidades envolvidas no evento (índices em w->entities, -1 = nenhuma).
typedef struct {
    int a, b, self;
} EventContext;

static Entity *resolve(World *w, const Target *t, const EventContext *ctx) {
    int i = -1;
    switch (t->kind) {
    case TARGET_A: i = ctx->a; break;
    case TARGET_B: i = ctx->b; break;
    case TARGET_SELF: i = ctx->self; break;
    case TARGET_ID:
        // Por id: só entidades vivas. Se já foi destruída, a ação não faz nada.
        for (int j = 0; j < w->count; j++) {
            if (!w->entities[j].dead && strcmp(w->entities[j].id, t->id) == 0) { i = j; break; }
        }
        break;
    }
    return i >= 0 ? &w->entities[i] : NULL;
}

static void do_spawn(World *w, const Scene *s, const RuleAction *a, const EventContext *ctx) {
    float x = a->x, y = a->y;
    if (a->has_at) {
        const Entity *at = resolve(w, &a->target, ctx);
        if (at == NULL) return;
        x = at->x;
        y = at->y;
    }
    x += a->offset_x;
    y += a->offset_y;
    if (a->has_random) {
        // Sorteia sempre x e depois y: a ordem faz parte do determinismo.
        x += (float)rng_range(&w->rng, a->range_x[0], a->range_x[1]);
        y += (float)rng_range(&w->rng, a->range_y[0], a->range_y[1]);
    }
    if (w->count + w->pending_count >= MAX_WORLD_ENTITIES) {
        if (w->dropped_spawns++ == 0) w->first_drop_tick = w->total_ticks;
        return;
    }
    Entity *e = &w->pending[w->pending_count++];
    *e = s->prefabs[a->prefab].entity;
    snprintf(e->id, sizeof e->id, "%s#%lld", s->prefabs[a->prefab].name, w->next_spawn++);
    e->x = x;
    e->y = y;
    if (a->has_velocity) { e->vx = a->vx; e->vy = a->vy; }
    e->outside = outside_sides(e, s);
}

// reflect: inverte a velocidade no eixo. Em colisão, também empurra o alvo
// para fora da caixa do outro e faz a velocidade apontar para longe dele
// (assim não "gruda" se continuar sobreposto no passo seguinte).
static void do_reflect(World *w, Entity *t, int axis, const EventContext *ctx) {
    const Entity *other = NULL;
    if (ctx->a >= 0 && ctx->b >= 0) {
        other = &w->entities[t == &w->entities[ctx->a] ? ctx->b : ctx->a];
    }
    float *pos = axis == 0 ? &t->x : &t->y;
    float *vel = axis == 0 ? &t->vx : &t->vy;
    if (other == NULL || other == t) {
        *vel = -*vel;
        return;
    }
    float opos = axis == 0 ? other->x : other->y;
    float half = axis == 0 ? (t->box_w + other->box_w) / 2 : (t->box_h + other->box_h) / 2;
    float dir = *pos >= opos ? 1.0f : -1.0f;
    float overlap = half - fabsf(*pos - opos);
    if (overlap > 0) *pos += dir * overlap;
    *vel = dir * fabsf(*vel);
}

static void run_action(World *w, const Scene *s, const RuleAction *a, const EventContext *ctx) {
    Entity *t = NULL;
    switch (a->kind) {
    case DO_ADD_VAR: w->vars[a->var] += a->value; break;
    case DO_SET_VAR: w->vars[a->var] = a->value; break;
    case DO_DESTROY:
        if ((t = resolve(w, &a->target, ctx)) != NULL) t->dead = true;
        break;
    case DO_SPAWN: do_spawn(w, s, a, ctx); break;
    case DO_SET_POSITION:
        if ((t = resolve(w, &a->target, ctx)) != NULL) { t->x = a->x; t->y = a->y; }
        break;
    case DO_SET_VELOCITY:
        if ((t = resolve(w, &a->target, ctx)) != NULL) { t->vx = a->x; t->vy = a->y; }
        break;
    case DO_REFLECT:
        if ((t = resolve(w, &a->target, ctx)) != NULL) do_reflect(w, t, a->axis, ctx);
        break;
    case DO_RANDOM_VELOCITY:
        if ((t = resolve(w, &a->target, ctx)) != NULL) {
            t->vx = (float)rng_range(&w->rng, a->range_x[0], a->range_x[1]);
            t->vy = (float)rng_range(&w->rng, a->range_y[0], a->range_y[1]);
        }
        break;
    case DO_RESTART: w->restart = true; break;
    }
}

static bool condition_holds(const World *w, const Condition *c) {
    double v = w->vars[c->var];
    switch (c->op) {
    case CMP_EQ: return v == c->value;
    case CMP_NE: return v != c->value;
    case CMP_LT: return v < c->value;
    case CMP_LTE: return v <= c->value;
    case CMP_GT: return v > c->value;
    case CMP_GTE: return v >= c->value;
    }
    return false;
}

// Dispara a regra: confere as condições (no momento do disparo) e roda as ações em ordem.
static void fire(World *w, const Scene *s, const Rule *r, int a, int b, int self) {
    for (int i = 0; i < r->condition_count; i++) {
        if (!condition_holds(w, &r->conditions[i])) return;
    }
    EventContext ctx = {a, b, self};
    for (int i = 0; i < r->action_count; i++) run_action(w, s, &r->actions[i], &ctx);
}

static void run_rule(World *w, const Scene *s, const Rule *r, uint32_t pressed) {
    const RuleEvent *ev = &r->when;
    switch (ev->kind) {
    case EVENT_START:
        if (w->tick == 1) fire(w, s, r, -1, -1, -1);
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
            if (!e->dead && has_tag(e, ev->tag) && (e->just_left & ev->sides)) fire(w, s, r, -1, -1, i);
        }
        break;
    case EVENT_COLLISION:
        // Cada par (a com tag_a, b com tag_b, a != b) uma vez. Com a mesma
        // tag dos dois lados, só os pares a antes de b, para não repetir.
        for (int i = 0; i < w->count; i++) {
            for (int j = ev->tag_a == ev->tag_b ? i + 1 : 0; j < w->count; j++) {
                const Entity *a = &w->entities[i], *b = &w->entities[j];
                if (a->dead) break;
                if (i == j || b->dead || !a->has_collider || !b->has_collider) continue;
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

static void control_behaviors(Entity *e, uint32_t held, float dt) {
    for (int k = 0; k < e->behavior_count; k++) {
        const Behavior *b = &e->behaviors[k];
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

static void border_behaviors(Entity *e, const Scene *s) {
    float hw, hh;
    half_size(e, &hw, &hh);
    float W = (float)s->width, H = (float)s->height;
    for (int k = 0; k < e->behavior_count; k++) {
        const Behavior *b = &e->behaviors[k];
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
        if (e->behaviors[k].kind == BEHAVIOR_DESTROY_OFFSCREEN && e->just_left) e->dead = true;
    }
}

void world_step(World *w, const Scene *s, uint32_t held, float dt) {
    w->tick++;
    w->total_ticks++;

    // 1. Entrada: "pressed" = apertada agora e solta no passo anterior.
    uint32_t pressed = held & ~w->held_prev;
    w->held_prev = held;

    // 2-4. Comportamentos e movimento, entidade por entidade, em ordem de criação.
    for (int i = 0; i < w->count; i++) {
        Entity *e = &w->entities[i];
        control_behaviors(e, held, dt);
        e->x += e->vx * dt;
        e->y += e->vy * dt;
        border_behaviors(e, s);
    }

    // 5. Regras.
    for (int r = 0; r < s->rule_count; r++) run_rule(w, s, &s->rules[r], pressed);

    // 6. Fim do passo.
    if (w->restart) {
        world_reset(w, s);  // o gerador aleatório NÃO volta ao início
        return;
    }
    int kept = 0;
    for (int i = 0; i < w->count; i++) {
        if (!w->entities[i].dead) w->entities[kept++] = w->entities[i];
    }
    w->count = kept;
    for (int i = 0; i < w->pending_count; i++) w->entities[w->count++] = w->pending[i];
    w->pending_count = 0;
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
            "\"scene_tick\":%lld,\"vars\":{", w->total_ticks,
            (double)w->total_ticks / s->tick_rate, w->tick);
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
    fputs("]}\n", f);
}

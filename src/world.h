// world.h — o jogo rodando: entidades vivas, variáveis e o passo da simulação.
//
// A cena (scene.h) é a descrição estática, lida do arquivo e nunca muda.
// O mundo é o estado que muda a cada passo. Ele começa como cópia da cena
// e volta a ser cópia dela no "restart".
//
// Este módulo não usa janela, teclado nem relógio: recebe as ações
// apertadas (um bit por ação) e avança exatamente um passo de tempo fixo.
// Mesma cena + mesmas entradas = mesmo resultado, em qualquer máquina.
#ifndef WORLD_H
#define WORLD_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "scene.h"

#define MAX_WORLD_ENTITIES 1024

typedef struct {
    long long tick;            // passos desde o início ou o último restart
    long long total_ticks;     // passos desde que o programa começou
    double vars[MAX_VARS];     // mesma ordem de Scene.vars

    int count;                 // entidades vivas, em ordem de criação
    Entity entities[MAX_WORLD_ENTITIES];

    int pending_count;         // criadas por spawn neste passo (entram no fim dele)
    Entity pending[MAX_WORLD_ENTITIES];

    long long next_spawn;      // número do próximo id gerado ("bala#N")
    uint64_t rng;              // estado do gerador aleatório (rng.h)
    uint32_t held_prev;        // ações apertadas no passo anterior
    uint32_t held;             // ações apertadas neste passo (action_held)
    bool restart;              // pedido de restart, aplicado no fim do passo

    int state;                 // estado atual (índice em Scene.states; 0 se não há estados)
    int next_state;            // pedido de set_state, aplicado no fim do passo (-1 = nenhum)
    long long state_tick;      // passos desde que entrou no estado atual

    float cam_x, cam_y;        // canto superior esquerdo da visão ("camera"); 0,0 sem câmera

    // Erros de execução (aparecem no --dump-state).
    long long dropped_spawns;  // spawns ignorados por falta de espaço
    long long first_drop_tick; // total_ticks do primeiro deles
    long long dropped_timers;  // start_timer ignorados (entidade já com MAX_ENTITY_TIMERS)
    long long first_timer_drop_tick;
} World;

// Prepara o mundo a partir da cena (semente, variáveis, entidades).
void world_init(World *w, const Scene *s);

// Avança um passo de `dt` segundos. `held` tem um bit por ação de
// Scene.actions: bit i ligado = ação i apertada neste passo.
void world_step(World *w, const Scene *s, uint32_t held, float dt);

// true se a entidade existe no jogo no estado atual ("active_in").
// Inativa: parada, invisível e fora de colisões e eventos.
bool world_entity_active(const World *w, const Entity *e);

// true se a entidade está parada no estado atual ("frozen_in").
bool world_entity_frozen(const World *w, const Entity *e);

// Texto da entidade com as {variáveis} já substituídas pelos valores.
void world_text(const World *w, const Scene *s, const Entity *e, char *out, size_t size);

// Escreve o estado em JSON (formato "engine-state", versão 2).
void world_dump(const World *w, const Scene *s, FILE *f);

#endif

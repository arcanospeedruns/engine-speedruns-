// replay.h — entradas gravadas, tick a tick.
//
// Em vez de ler o teclado, a engine pode ler um arquivo que diz quais
// ações estão apertadas em cada passo da simulação. Assim um teste (ou a
// IA) "joga" sempre do mesmo jeito e confere o resultado.
//
// Formato:
//   {
//     "format": "engine-inputs",
//     "version": 1,
//     "segments": [
//       { "ticks": 30, "hold": ["right"] },       // 30 passos segurando "direita"
//       { "ticks": 10, "hold": [] },              // 10 passos sem nada
//       { "ticks": 20, "hold": ["up", "left"] }
//     ]
//   }
// Ações válidas: "left", "right", "up", "down". Depois do último segmento,
// nenhuma ação fica apertada.
#ifndef REPLAY_H
#define REPLAY_H

#include <stdbool.h>

#include "scene.h"

#define MAX_SEGMENTS 4096

typedef struct {
    bool left, right, up, down;
} InputState;

typedef struct {
    int ticks;
    InputState hold;
} ReplaySegment;

typedef struct {
    int count;
    ReplaySegment segments[MAX_SEGMENTS];
} Replay;

// Lê e valida o arquivo de entradas. Os erros usam o mesmo formato da cena.
bool replay_load(const char *file_path, Replay *out, SceneErrors *errors);

// Entrada do passo número `tick` (começando em 0).
InputState replay_input_at(const Replay *r, long tick);

#endif

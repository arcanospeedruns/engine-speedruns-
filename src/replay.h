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
// As ações válidas são as da cena: as chaves de "actions" numa cena v2, ou
// "left", "right", "up", "down" numa cena v1. Cada uma no máximo uma vez
// por segmento. Depois do último segmento, nenhuma ação fica apertada.
// As chaves e os erros seguem as mesmas regras da cena (json_check.h).
#ifndef REPLAY_H
#define REPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "json_check.h"
#include "scene.h"

#define MAX_SEGMENTS 4096

typedef struct {
    int ticks;
    uint32_t hold;             // bit i ligado = ação i de Scene.actions apertada
} ReplaySegment;

typedef struct {
    int count;
    ReplaySegment segments[MAX_SEGMENTS];
} Replay;

#define REPLAY_FORMAT_NAME "engine-inputs"
#define REPLAY_FORMAT_VERSION 1
#define MAX_SEGMENT_TICKS 10000000

// Lê e valida o arquivo de entradas ("-" lê da entrada padrão), conferindo
// os nomes de ação contra a cena. Os erros usam o mesmo formato da cena.
bool replay_load(const char *file_path, const Scene *scene, Replay *out, JsonErrors *errors);

// Ações apertadas no passo número `tick` (começando em 0).
uint32_t replay_input_at(const Replay *r, long long tick);

#endif

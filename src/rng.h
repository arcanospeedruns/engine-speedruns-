// rng.h — gerador de números aleatórios determinístico.
//
// A engine nunca usa rand(): o resultado de rand() muda de um sistema para
// outro, e o jogo precisa dar o mesmo resultado em qualquer máquina com a
// mesma "seed" da cena. Usamos o SplitMix64 (Steele, Lea e Flood, 2014):
// poucas linhas, só operações com inteiros de 64 bits, rápido, e aceita
// qualquer semente, inclusive 0.
#ifndef RNG_H
#define RNG_H

#include <stdint.h>

// Próximo número de 64 bits. `state` avança a cada chamada.
static inline uint64_t rng_next(uint64_t *state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// Número real em [min, max]. Os 53 bits de cima viram um double em [0, 1)
// de forma exata, então o resultado é o mesmo em qualquer máquina.
static inline double rng_range(uint64_t *state, double min, double max) {
    double unit = (double)(rng_next(state) >> 11) * (1.0 / 9007199254740992.0);
    return min + (max - min) * unit;
}

// Inteiro em [a, b] (inclusive), como double. Mesmo sorteio de rng_range,
// arredondado para baixo; o min() cobre o caso raro de cair exatamente em b+1.
static inline double rng_int(uint64_t *state, double a, double b) {
    double v = a + (double)(long long)((b - a + 1) * ((double)(rng_next(state) >> 11) *
                                                      (1.0 / 9007199254740992.0)));
    return v > b ? b : v;
}

#endif

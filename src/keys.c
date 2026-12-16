// keys.c — tabela de nomes de tecla (ver keys.h).
//
// KEY_ESCAPE fica de fora de propósito: Esc fecha a janela da engine.
#include "keys.h"

#include <string.h>

#include "raylib.h"

typedef struct {
    const char *name;
    int code;
} KeyName;

// K(X) vira { "KEY_X", KEY_X }: o nome na cena é igual ao da raylib.
#define K(x) { "KEY_" #x, KEY_##x }

static const KeyName keys[] = {
    K(A), K(B), K(C), K(D), K(E), K(F), K(G), K(H), K(I), K(J), K(K), K(L), K(M),
    K(N), K(O), K(P), K(Q), K(R), K(S), K(T), K(U), K(V), K(W), K(X), K(Y), K(Z),
    K(ZERO), K(ONE), K(TWO), K(THREE), K(FOUR), K(FIVE), K(SIX), K(SEVEN), K(EIGHT), K(NINE),
    K(UP), K(DOWN), K(LEFT), K(RIGHT),
    K(SPACE), K(ENTER), K(TAB), K(BACKSPACE),
    K(LEFT_SHIFT), K(RIGHT_SHIFT), K(LEFT_CONTROL), K(RIGHT_CONTROL), K(LEFT_ALT), K(RIGHT_ALT),
    K(F1), K(F2), K(F3), K(F4), K(F5), K(F6), K(F7), K(F8), K(F9), K(F10), K(F11), K(F12),
};

#undef K

int key_from_name(const char *name) {
    for (int i = 0; i < key_count(); i++) {
        if (strcmp(keys[i].name, name) == 0) return keys[i].code;
    }
    return -1;
}

int key_count(void) { return (int)(sizeof keys / sizeof keys[0]); }

const char *key_name(int i) { return keys[i].name; }

// keys.h — nomes de tecla aceitos em "actions" (formato da cena v2).
//
// A cena diz "KEY_W", "KEY_UP" etc., com os mesmos nomes das constantes da
// raylib. Só os nomes desta tabela são aceitos; qualquer outro é erro de
// validação (com sugestão do nome mais parecido).
#ifndef KEYS_H
#define KEYS_H

// Código raylib da tecla `name`, ou -1 se o nome não existe na tabela.
int key_from_name(const char *name);

// Quantidade de nomes e o nome de número `i` (para sugestões e para a doc).
int key_count(void);
const char *key_name(int i);

#endif

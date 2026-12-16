# Formato da cena (versão 1)

A cena é um arquivo JSON. A engine lê, valida e só abre a janela se estiver tudo certo.
O formato é rígido de propósito: campo desconhecido, tipo errado ou referência
quebrada viram erro, nunca um comportamento "adivinhado".

## Exemplo

```json
{
  "format": "engine-scene",
  "version": 1,
  "tick_rate": 60,
  "window": { "width": 800, "height": 450, "title": "meu jogo", "background": [18, 20, 36] },
  "sprites": { "nave": "../assets/nave.png" },
  "entities": [
    { "id": "jogador", "sprite": "nave", "position": [400, 300], "scale": 4, "input": { "speed": 240 } },
    { "id": "inimigo", "sprite": "nave", "position": [100, 90], "velocity": [60, 0], "rotation": 180 }
  ]
}
```

## Raiz

| campo       | tipo    | obrigatório | padrão | descrição |
|-------------|---------|-------------|--------|-----------|
| `format`    | texto   | sim | — | sempre `"engine-scene"` |
| `version`   | inteiro | sim | — | sempre `1` (por enquanto) |
| `tick_rate` | inteiro 1–1000 | não | 60 | passos de simulação por segundo |
| `window`    | objeto  | sim | — | ver abaixo |
| `sprites`   | objeto  | não | `{}` | nome → caminho da imagem |
| `entities`  | array   | sim | — | lista de entidades |

## `window`

| campo        | tipo | obrigatório | padrão | descrição |
|--------------|------|-------------|--------|-----------|
| `width`      | inteiro 64–8192 | sim | — | largura em pixels |
| `height`     | inteiro 64–8192 | sim | — | altura em pixels |
| `title`      | texto | não | `"engine"` | título da janela |
| `background` | cor  | não | `[0, 0, 0]` | cor de fundo |

## `sprites`

Objeto em que cada chave é o nome do sprite e o valor é o caminho do arquivo
(PNG). O caminho é **relativo à pasta do arquivo da cena**.

## Entidade

| campo      | tipo | obrigatório | padrão | descrição |
|------------|------|-------------|--------|-----------|
| `id`       | texto | sim | — | nome único na cena |
| `sprite`   | texto | sim | — | nome declarado em `sprites` |
| `position` | `[x, y]` | sim | — | centro da entidade, em pixels; (0,0) é o canto superior esquerdo, y cresce para baixo |
| `velocity` | `[vx, vy]` | não | `[0, 0]` | movimento constante, pixels por segundo |
| `scale`    | número | não | `1` | 1 = tamanho original da imagem |
| `rotation` | número | não | `0` | graus, sentido horário, em torno do centro |
| `tint`     | cor | não | `[255, 255, 255]` | multiplica as cores da imagem |
| `input`    | `{ "speed": número }` | não | — | se presente, setas/WASD movem a entidade nessa velocidade (px/s) |

**Cor** é `[r, g, b]` ou `[r, g, b, a]`, inteiros de 0 a 255.

## Erros

A resposta da engine é um único documento JSON na saída padrão (stdout):

```json
{"ok":false,"file":"cena.json","errors":[
  {"path":"$.entities[0].positon","message":"campo desconhecido; você quis dizer \"position\"? Campos aceitos aqui: id, sprite, position, velocity, scale, rotation, tint, input"}
],"truncated":false}
```

- `path` aponta exatamente o campo com problema (`$` é a raiz).
- Todos os erros aparecem de uma vez, não só o primeiro (até 32; `truncated` avisa se houve mais).
- Chave repetida no mesmo objeto é erro (o JSON aceitaria, mas só a primeira valeria).
- Números infinitos ou fora da faixa de cada campo são erro.
- Texto depois do fim do JSON é erro.
- `engine cena.json --check` valida sem abrir janela: código de saída 0 = ok, 1 = erro.

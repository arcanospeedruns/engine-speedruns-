# Formato da cena (versão 2)

A cena é um arquivo JSON que descreve o jogo inteiro: janela, teclas, variáveis,
entidades e regras. Não há código: a lógica é feita com **comportamentos
prontos** e **regras** do tipo *quando evento, se condições, faça ações*.
A engine confere tudo antes de rodar; campo desconhecido, tipo errado ou nome
que não existe viram erro com o caminho exato, nunca um comportamento "adivinhado".

Convenções: posição é o **centro** da entidade, em pixels; (0,0) é o canto
superior esquerdo; **y cresce para baixo**. Velocidade em pixels por segundo.
Cor é `[r, g, b]` ou `[r, g, b, a]`, inteiros 0–255. Nomes (ações, variáveis,
tags, prefabs, ids) são texto não vazio, até 63 caracteres, sem `#`.

## Exemplo (pong resumido; o completo está em `scenes/pong.json`)

```json
{
  "format": "engine-scene",
  "version": 2,
  "seed": 7,
  "window": { "width": 800, "height": 450, "title": "pong", "background": [12, 14, 28] },
  "actions": { "p1_up": ["KEY_W"], "p1_down": ["KEY_S"], "p2_up": ["KEY_UP"], "p2_down": ["KEY_DOWN"] },
  "vars": { "pontos_esq": 0, "pontos_dir": 0 },
  "prefabs": {
    "raquete": { "tags": ["raquete"], "shape": { "rect": [12, 80] }, "collider": { "box": [12, 80] } }
  },
  "entities": [
    { "id": "placar", "position": [400, 36], "text": { "value": "{pontos_esq}   {pontos_dir}", "size": 40 } },
    { "id": "p1", "prefab": "raquete", "position": [30, 225],
      "behaviors": [ { "axis_move": { "up": "p1_up", "down": "p1_down", "speed": 360, "clamp_to_window": true } } ] },
    { "id": "p2", "prefab": "raquete", "position": [770, 225],
      "behaviors": [ { "axis_move": { "up": "p2_up", "down": "p2_down", "speed": 360, "clamp_to_window": true } } ] },
    { "id": "bola", "position": [400, 225], "tags": ["bola"],
      "shape": { "circle": 8, "color": [255, 210, 80] }, "collider": { "box": [16, 16] },
      "behaviors": [ { "bounce_window": { "sides": ["top", "bottom"] } } ] }
  ],
  "rules": [
    { "when": { "start": true },
      "do": [ { "random_velocity": { "target": "bola", "x": [260, 260], "y": [-180, 180] } } ] },
    { "when": { "collision": ["raquete", "bola"] },
      "do": [ { "reflect": { "target": "b", "axis": "x" } } ] },
    { "when": { "exits_window": "bola", "side": "left" },
      "do": [ { "add_var": { "var": "pontos_dir", "value": 1 } },
              { "set_position": { "target": "self", "position": [400, 225] } },
              { "random_velocity": { "target": "self", "x": [-260, -260], "y": [-180, 180] } } ] }
  ]
}
```

Outro exemplo, com tiros e inimigos criados durante o jogo: `scenes/nave.json`.

## Raiz

| campo | tipo | obrigatório | padrão | descrição |
|-------|------|-------------|--------|-----------|
| `format`    | texto | sim | — | sempre `"engine-scene"` |
| `version`   | inteiro | sim | — | `2` (`1` é o formato antigo, ver o fim) |
| `tick_rate` | inteiro 1–1000 | não | 60 | passos de simulação por segundo |
| `seed`      | inteiro 0–2⁵³−1 | não | 0 | semente do sorteio (`random_*`); mesma semente, mesmo jogo |
| `window`    | objeto | sim | — | `width`, `height` (inteiros 64–8192, obrigatórios), `title` (texto), `background` (cor) |
| `sprites`   | objeto | não | `{}` | nome → caminho de imagem PNG, relativo à pasta da cena |
| `actions`   | objeto | não | `{}` | nome da ação → array de 1 a 8 teclas (até 32 ações) |
| `vars`      | objeto | não | `{}` | nome → número inicial (até 64; faixa ±1e15) |
| `prefabs`   | objeto | não | `{}` | nome → componentes (modelo para entidades e `spawn`; até 64) |
| `entities`  | array | sim | — | entidades iniciais (até 256) |
| `rules`     | array | não | `[]` | regras (até 128) |

**Teclas** (nomes iguais aos da raylib): `KEY_A`…`KEY_Z`, `KEY_ZERO`…`KEY_NINE`,
`KEY_UP`, `KEY_DOWN`, `KEY_LEFT`, `KEY_RIGHT`, `KEY_SPACE`, `KEY_ENTER`, `KEY_TAB`,
`KEY_BACKSPACE`, `KEY_LEFT_SHIFT`, `KEY_RIGHT_SHIFT`, `KEY_LEFT_CONTROL`,
`KEY_RIGHT_CONTROL`, `KEY_LEFT_ALT`, `KEY_RIGHT_ALT`, `KEY_F1`…`KEY_F12`.
Esc não pode ser usada (fecha a janela).

## Entidade e prefab

Uma entidade tem `id` e `position` e qualquer combinação dos componentes abaixo.
Um prefab tem só componentes (sem `id`, `prefab` e `position`).

| campo | tipo | padrão | descrição |
|-------|------|--------|-----------|
| `id`        | texto | obrigatório | nome único; as regras usam como alvo |
| `prefab`    | texto | — | copia os componentes do prefab; os campos da entidade sobrescrevem |
| `position`  | `[x, y]` | obrigatório | centro, em pixels |
| `velocity`  | `[vx, vy]` | `[0, 0]` | pixels por segundo |
| `layer`     | inteiro −1000–1000 | 0 | ordem de desenho: menor primeiro; empate = ordem de criação |
| `tags`      | array de texto | `[]` | grupos usados pelas regras (até 32 tags diferentes na cena) |
| `shape`     | `{"rect": [w, h]}` ou `{"circle": raio}`, mais `"color"` opcional (branco) | — | desenho geométrico |
| `sprite`    | `{"image": nome, "scale": 1, "rotation": 0, "tint": cor}` | — | imagem de `sprites`; rotação em graus, sentido horário |
| `text`      | `{"value": texto, "size": 20, "color": cor}` | — | texto centrado na posição; `{nome}` mostra a variável `nome` |
| `collider`  | `{"box": [w, h]}` | — | caixa de colisão centrada na posição (sem ela, não colide) |
| `behaviors` | array de comportamentos | `[]` | até 4, cada tipo no máximo uma vez |

- **Sobrescrita é por componente inteiro.** `"shape"` na entidade substitui o
  `shape` do prefab inteiro (não mistura `color` de um com `rect` do outro);
  o mesmo vale para `tags`, `behaviors`, `text`, `sprite` e `collider`.
- Desenho dentro da entidade: forma, depois imagem, depois texto.
- Em `text.value`, `{` e `}` são reservados: cada `{nome}` tem que ser uma
  variável de `vars`. Números inteiros aparecem sem casas (`3`), os outros com
  até 6 algarismos (`0.5`).
- Colisão é sempre entre caixas alinhadas aos eixos (AABB). Um círculo colide
  como a caixa que você der em `collider`; use `[2*raio, 2*raio]`.
- **Tamanho** da entidade para as bordas da janela: a `collider.box`; sem ela,
  o `shape`; sem os dois, um ponto. (O tamanho do sprite não conta.)

## Comportamentos

Cada item de `behaviors` é um objeto com **uma** chave, o tipo: `{"wrap_window": {}}`.

| tipo | parâmetros | o que faz |
|------|-----------|-----------|
| `axis_move` | `up`, `down`, `left`, `right`: nomes de ação (pelo menos um); `speed` (obrigatório, px/s); `clamp_to_window`: booleano (padrão `false`) | a cada passo, `vx = (right − left) × speed` se `left` ou `right` foi dado; `vy = (down − up) × speed` se `up` ou `down` foi dado (eixo sem ação não é mexido; diagonal não é normalizada). Com `clamp_to_window`, o tamanho da entidade não passa das bordas |
| `bounce_window` | `sides`: array de `"left"`, `"right"`, `"top"`, `"bottom"` (padrão: as 4) | ao encostar numa dessas bordas, volta para dentro e a velocidade daquele eixo passa a apontar para dentro |
| `wrap_window` | nenhum (`{}`) | ao sair totalmente por um lado, reaparece do lado oposto |
| `destroy_offscreen` | nenhum (`{}`) | é destruída no passo em que fica totalmente fora da janela |

## Regras

```json
{ "when": EVENTO, "if": [CONDIÇÃO, ...], "do": [AÇÃO, ...] }
```

`if` é opcional (até 8; todas precisam valer). `do` tem de 1 a 16 ações, feitas
em ordem. As condições são conferidas no momento de cada disparo.

### Eventos (`when`)

| evento | dispara | entidades do evento |
|--------|---------|---------------------|
| `{"collision": ["tagA", "tagB"]}` | uma vez por passo para cada par sobreposto: `a` com tagA, `b` com tagB, `a ≠ b`, os dois com `collider` (encostar não conta). Com tagA = tagB, cada par uma vez só | `a`, `b` |
| `{"exits_window": "tag", "side": "left"}` | no passo em que uma entidade com a tag passa a estar **totalmente** fora da janela por esse lado. `side`: `left`, `right`, `top`, `bottom` ou `any` (padrão) | `self` |
| `{"action_pressed": "nome"}` | no passo em que a ação passou de solta para apertada | — |
| `{"every_ticks": n}` | nos passos n, 2n, 3n… (contados desde o início ou o último `restart`) | — |
| `{"start": true}` | no primeiro passo (e no primeiro depois de cada `restart`) | — |

### Condições (`if`)

`{"var": "nome", OPERADOR: número}`, com exatamente um operador:
`eq` (=), `ne` (≠), `lt` (<), `lte` (≤), `gt` (>), `gte` (≥).
Ex.: `{"var": "vidas", "lte": 0}`.

### Alvos

| alvo | onde vale | quem é |
|------|-----------|--------|
| `"a"`, `"b"` | só em regras `collision` | as duas entidades que colidiram |
| `"self"` | só em regras `exits_window` | a entidade que saiu |
| um `id` de `entities` | em qualquer regra | essa entidade, se ainda existir (senão a ação não faz nada) |

### Ações (`do`)

Cada ação é um objeto com **uma** chave, o tipo.

| ação | formato | o que faz |
|------|---------|-----------|
| `add_var` | `{"add_var": {"var": "pontos", "value": 1}}` | soma `value` à variável |
| `set_var` | `{"set_var": {"var": "pontos", "value": 0}}` | muda a variável para `value` |
| `destroy` | `{"destroy": ALVO}` | marca o alvo para sumir no fim do passo; ele não dispara mais eventos neste passo |
| `spawn` | `{"spawn": {"prefab": "tiro", "at": ALVO}}` ou `{"spawn": {"prefab": "tiro", "position": [x, y]}}`; opcionais: `"offset": [dx, dy]`, `"random_offset": {"x": [min, max], "y": [min, max]}`, `"velocity": [vx, vy]` | cria uma entidade do prefab na posição do alvo (ou em `position`), mais `offset`, mais um sorteio de `random_offset`. `velocity` substitui a do prefab. A entidade entra no fim do passo, com id `"<prefab>#<n>"` (n = 1, 2, 3… em ordem de criação) |
| `set_position` | `{"set_position": {"target": ALVO, "position": [x, y]}}` | move o alvo |
| `set_velocity` | `{"set_velocity": {"target": ALVO, "velocity": [vx, vy]}}` | muda a velocidade |
| `reflect` | `{"reflect": {"target": ALVO, "axis": "x"}}` | em regra `collision` com alvo `a` ou `b`: empurra o alvo para fora da caixa do outro naquele eixo e faz a velocidade do eixo apontar para longe dele. Fora disso: inverte o sinal da velocidade do eixo |
| `random_velocity` | `{"random_velocity": {"target": ALVO, "x": [min, max], "y": [min, max]}}` | sorteia `vx` em [min, max] e depois `vy` (use `[v, v]` para um valor fixo) |
| `restart` | `{"restart": true}` | no fim do passo, variáveis e entidades voltam ao início da cena; o sorteio **não** volta (continua a sequência) |

## Ordem de um passo

Sempre a mesma, para o resultado ser reproduzível:

1. **Entrada**: quais ações estão apertadas; "pressed" = apertada agora e solta no passo anterior.
2. Para cada entidade, em ordem de criação:
   a. `axis_move` define a velocidade;
   b. **movimento**: `posição += velocidade × (1 / tick_rate)`;
   c. bordas: `clamp_to_window`, `bounce_window`, `wrap_window` (na ordem da lista `behaviors`);
   d. marca por quais lados ela passou a ficar totalmente fora; `destroy_offscreen` destrói.
3. **Regras**, na ordem da lista `rules`; dentro de cada regra, entidades em ordem de criação.
4. **Fim do passo**: some quem foi destruído; entram as criadas por `spawn`, na ordem
   em que foram pedidas; se houve `restart`, a cena volta ao início.

Limite: 1024 entidades vivas. Um `spawn` além disso é ignorado e aparece em
`runtime_errors` no estado (code `too_many`).

## Estado (`--dump-state`)

```json
{"format":"engine-state","version":2,"tick":120,"time":2,"scene_tick":120,"vars":{"pontos_esq":1,"pontos_dir":0},"entities":[
  {"id":"placar","position":[400,36],"velocity":[0,0],"layer":0,"tags":[],"text":{"value":"1   0","size":40,"color":[200,200,220,255]}},
  {"id":"tiro#3","prefab":"tiro","position":[240,500],"velocity":[0,-480],"layer":0,"tags":["tiro"],"shape":{"rect":[4,12],"color":[255,230,90,255]},"collider":{"box":[4,12]},"behaviors":["destroy_offscreen"]}
],"runtime_errors":[]}
```

- `tick`: passos desde o começo do programa; `scene_tick`: desde o início ou o último `restart`.
- `vars` na ordem de declaração; entidades vivas em ordem de criação, uma por linha.
- `id`, `position`, `velocity`, `layer` e `tags` sempre aparecem; os outros
  componentes só se a entidade os tem. `text.value` já vem com as variáveis substituídas.
- Mesma cena, mesmas entradas e mesmo número de passos dão o mesmo arquivo, byte a byte.

## Entradas gravadas (`--inputs`)

```json
{
  "format": "engine-inputs",
  "version": 1,
  "segments": [
    { "ticks": 30, "hold": ["p2_up"] },
    { "ticks": 10, "hold": [] },
    { "ticks": 1, "hold": ["p1_up", "reiniciar"] }
  ]
}
```

| campo | tipo | descrição |
|-------|------|-----------|
| `format`   | texto | sempre `"engine-inputs"` |
| `version`  | inteiro | sempre `1` |
| `segments` | array (até 4096) | cada segmento segura as ações de `hold` por `ticks` passos (inteiro 1–10000000) |

As ações válidas são as chaves de `actions` da cena (numa cena v1: `left`,
`right`, `up`, `down`), cada uma no máximo uma vez por segmento. Depois do
último segmento nenhuma ação fica apertada. Para "apertar" de novo
(`action_pressed`), deixe pelo menos um passo sem a ação entre os dois segmentos.

## Erros

A resposta da engine é um único documento JSON na saída padrão (stdout):

```json
{"ok":false,"file":"cena.json","errors":[
  {"path":"$.rules[1].when.collision[1]","code":"unknown_reference","message":"tag \"bol\" não existe (use a tag em \"tags\" de alguma entidade ou prefab); você quis dizer \"bola\"? Opções: raquete, bola"}
],"truncated":false}
```

- `path` aponta exatamente o campo com problema (`$` é a raiz).
- `code` é o tipo do erro, um identificador fixo em inglês (tabela abaixo).
  Programas devem decidir pelo `code`; a `message` é para leitura, em
  português, e pode mudar de redação.
- Todos os erros aparecem de uma vez, não só o primeiro (até 32; `truncated` avisa se houve mais).
- Chave repetida no mesmo objeto é erro (o JSON aceitaria, mas só a primeira valeria).
- Texto depois do fim do JSON é erro; JSON quebrado informa linha e coluna.
- O arquivo de entradas gravadas segue as mesmas regras e o mesmo formato de erro.

### Códigos de erro

| `code` | quando acontece |
|--------|-----------------|
| `file_not_found`    | o arquivo (cena, entradas ou imagem de um sprite) não existe ou não abre |
| `file_read_failed`  | o arquivo abriu mas não deu para ler (ex.: é uma pasta) |
| `invalid_json`      | sintaxe JSON quebrada, texto depois do fim ou byte nulo; a mensagem traz linha e coluna |
| `unknown_field`     | campo (ou tipo de comportamento, evento ou ação) que não existe nesse lugar; sugere o nome mais parecido |
| `duplicate_key`     | a mesma chave duas vezes no mesmo objeto |
| `missing_field`     | campo obrigatório ausente (inclui: regra sem evento, condição sem operador) |
| `wrong_type`        | tipo errado (ex.: texto onde vai número), ou array com número errado de itens |
| `out_of_range`      | número fora da faixa do campo, infinito ou NaN |
| `not_integer`       | número com parte decimal onde vai inteiro |
| `invalid_value`     | valor do tipo certo mas não aceito (ex.: `format` errado, dois eventos numa regra, `rect` e `circle` juntos, `{` solto em texto, mínimo > máximo, `#` num nome) |
| `too_long`          | texto maior que o limite do campo |
| `empty_value`       | texto vazio onde é preciso um nome |
| `too_many`          | itens acima do máximo; também em `runtime_errors` do estado, quando um `spawn` passa do limite |
| `unknown_reference` | nome que não foi declarado: tecla, ação, variável, tag, prefab, sprite ou id; sugere o mais parecido |
| `wrong_context`     | `"a"`/`"b"` fora de regra `collision`, `"self"` fora de `exits_window`, ou `side` sem `exits_window` |
| `missing_collider`  | regra `collision` com uma tag que nenhuma entidade ou prefab com `collider` tem (a colisão nunca aconteceria) |
| `duplicate_id`      | `id` de entidade repetido |
| `duplicate_value`   | a mesma tag, borda, comportamento ou ação de replay repetida na mesma lista |
| `path_too_long`     | caminho da imagem, depois de juntar com a pasta da cena, passa de 255 caracteres |
| `unknown_action`    | ação desconhecida no `hold` de um replay; sugere a mais parecida |
| `image_load_failed` | a imagem existe mas não foi possível carregá-la (formato não suportado) |
| `file_write_failed` | não foi possível gravar o `--dump-state` ou o `--screenshot` |

## Linha de comando

- `engine cena.json --check` valida sem abrir janela. Com `--inputs`, valida também as entradas.
- `engine cena.json --frames N --dump-state -` roda N passos sem tela e imprime o estado.
- No lugar de `cena.json`, `-` lê a cena da entrada padrão; aí caminhos de imagem relativos
  valem a partir da pasta atual.
- Código de saída: `0` = ok; `1` = erro na cena, nas entradas ou ao gravar arquivos (detalhes
  no JSON em stdout); `2` = erro de uso da linha de comando (texto em stderr), por exemplo
  opção repetida, dois arquivos de cena, ou `--frames` que não é inteiro de 1 a 100000000.
- Avisos da raylib vão para stderr, para não misturar com o JSON de stdout.

## Versão 1 (formato antigo)

Continua aceito. Na leitura, a engine converte a cena v1 para o modelo da v2;
o estado (`--dump-state`) sai no formato da v2.

```json
{
  "format": "engine-scene", "version": 1, "tick_rate": 60,
  "window": { "width": 800, "height": 450 },
  "sprites": { "nave": "../assets/nave.png" },
  "entities": [
    { "id": "jogador", "sprite": "nave", "position": [400, 300], "scale": 4, "input": { "speed": 240 } }
  ]
}
```

Raiz: só `format`, `version`, `tick_rate`, `window`, `sprites`, `entities`.
Entidade v1: `id`, `sprite` (nome em `sprites`, obrigatório), `position`
(obrigatório), `velocity`, `scale`, `rotation`, `tint`, `input: {"speed": n}`
(setas ou WASD movem a entidade direto, sem mudar a velocidade; no estado
aparece como comportamento `"input"`). As ações são fixas: `left`, `right`,
`up`, `down`. Não há tags, regras, variáveis nem prefabs.

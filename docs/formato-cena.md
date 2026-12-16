# Formato da cena (versão 2)

A cena é um arquivo JSON que descreve o jogo inteiro: janela, teclas, variáveis,
entidades e regras. Não há código: a lógica é feita com **comportamentos
prontos** e **regras** do tipo *quando evento, se condições, faça ações*.
A engine confere tudo antes de rodar; campo desconhecido, tipo errado ou nome
que não existe viram erro com o caminho exato, nunca um comportamento "adivinhado".

Convenções: posição é o **centro** da entidade, em pixels; (0,0) é o canto
superior esquerdo; **y cresce para baixo**. Velocidade em pixels por segundo.
Cor é `[r, g, b]` ou `[r, g, b, a]`, inteiros 0–255. Nomes (ações, variáveis,
tags, prefabs, estados, timers, ids) são texto não vazio, até 63 caracteres, sem `#`.
Números de ações e condições podem vir de variáveis e sorteios (ver [Valores](#valores)).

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

Outros exemplos: `scenes/nave.json` (tiros e inimigos criados durante o jogo),
`scenes/snake.json` (cauda com `lifetime`, direção em variáveis, estados) e
`scenes/breakout.json` (tijolos em `grid`, `reflect` `auto` e com ângulo, `count`, menu e telas de fim).

## Raiz

| campo | tipo | obrigatório | padrão | descrição |
|-------|------|-------------|--------|-----------|
| `format`    | texto | sim | — | sempre `"engine-scene"` |
| `version`   | inteiro | sim | — | `2` (`1` é o formato antigo, ver o fim) |
| `tick_rate` | inteiro 1–1000 | não | 60 | passos de simulação por segundo |
| `seed`      | inteiro 0–2⁵³−1 | não | 0 | semente do sorteio (`random_*`, `{"random"}`...); mesma semente, mesmo jogo |
| `window`    | objeto | sim | — | `width`, `height` (inteiros 64–8192, obrigatórios), `title` (texto), `background` (cor) |
| `sprites`   | objeto | não | `{}` | nome → caminho de imagem PNG, relativo à pasta da cena |
| `actions`   | objeto | não | `{}` | nome da ação → array de 1 a 8 teclas (até 32 ações) |
| `vars`      | objeto | não | `{}` | nome → número inicial (até 64; faixa ±1e15) |
| `states`    | array de nomes | não | — | estados do jogo, ex. `["menu", "jogo", "fim"]`; o **primeiro é o inicial** (até 32). Ver [Estados](#estados) |
| `prefabs`   | objeto | não | `{}` | nome → componentes (modelo para entidades e `spawn`; até 64) |
| `entities`  | array | sim | — | entidades iniciais (até 1024, contando as geradas por `grid`) |
| `rules`     | array | não | `[]` | regras (até 128) |
| `camera`    | objeto | não | — | `{"follow": "id", "bounds": [x_min, y_min, x_max, y_max]}`: a câmera centra na entidade sem mostrar fora de `bounds`. Com `bounds`, "a janela" das bordas (`exits_window`, `bounce_window`, `wrap_window`, `destroy_offscreen`, `clamp_to_window`) passa a ser o mundo `bounds` |

**Teclas** (nomes iguais aos da raylib): `KEY_A`…`KEY_Z`, `KEY_ZERO`…`KEY_NINE`,
`KEY_UP`, `KEY_DOWN`, `KEY_LEFT`, `KEY_RIGHT`, `KEY_SPACE`, `KEY_ENTER`, `KEY_TAB`,
`KEY_BACKSPACE`, `KEY_LEFT_SHIFT`, `KEY_RIGHT_SHIFT`, `KEY_LEFT_CONTROL`,
`KEY_RIGHT_CONTROL`, `KEY_LEFT_ALT`, `KEY_RIGHT_ALT`, `KEY_F1`…`KEY_F12`.
Esc não pode ser usada (fecha a janela).

## Entidade e prefab

Uma entidade tem `id` e `position` e qualquer combinação dos componentes abaixo.
Um prefab tem só componentes (sem `id`, `prefab`, `position` e `grid`).

| campo | tipo | padrão | descrição |
|-------|------|--------|-----------|
| `id`        | texto | obrigatório | nome único; as regras usam como alvo |
| `prefab`    | texto | — | copia os componentes do prefab; os campos da entidade sobrescrevem |
| `position`  | `[x, y]` | obrigatório | centro, em pixels |
| `grid`      | `{"cols": n, "rows": n, "spacing": [dx, dy]}` | — | repete a entidade numa grade (1–64 colunas e linhas). Ver abaixo |
| `velocity`  | `[vx, vy]` | `[0, 0]` | pixels por segundo |
| `layer`     | inteiro −1000–1000 | 0 | ordem de desenho: menor primeiro; empate = ordem de criação |
| `tags`      | array de texto | `[]` | grupos usados pelas regras (até 32 tags diferentes na cena) |
| `shape`     | `{"rect": [w, h]}`, `{"circle": raio}` ou `{"triangle": [w, h]}` (ponta para a frente), mais `"color"` opcional (branco) | — | desenho geométrico; gira com `rotation` |
| `rotation`  | número (graus) | 0 | direção da entidade: 0 = para cima, 90 = para a direita (sentido horário). Usada no desenho da forma, em `add_velocity_forward` e em `spawn` com `forward_*` |
| `sprite`    | `{"image": nome, "scale": 1, "rotation": 0, "tint": cor}` | — | imagem de `sprites`; rotação em graus, sentido horário |
| `text`      | `{"value": texto, "size": 20, "color": cor}` | — | texto centrado na posição; `{nome}` mostra a variável `nome` |
| `collider`  | `{"box": [w, h], "solid": false}` | — | caixa de colisão centrada na posição (sem ela, não colide). `"solid": true` = chão/parede: entidades com `body` não atravessam |
| `body`      | `{"gravity": px/s²}` | — | física de plataforma: a gravidade soma em `vy` a cada passo; a entidade anda um eixo de cada vez e é empurrada para fora dos sólidos, zerando **só** a velocidade do eixo que bateu. Ao cair em cima de um sólido fica `on_ground` neste passo. Precisa de `collider` |
| `screen_space` | booleano | `false` | HUD: desenhada na tela, sem câmera (placar, vidas) |
| `attach_to` | id | — | presa a outra entidade: a cada passo vai para a posição dela + `attach_offset` (`[dx, dy]`); some quando a outra some. Não anda sozinha |
| `frozen_in` | array de estados | — | nesses estados a entidade fica **visível mas parada** (sem mover, sem lifetime/timers); bom para a tela de fim |
| `behaviors` | array de comportamentos | `[]` | até 4, cada tipo no máximo uma vez |
| `lifetime`  | inteiro 1–10⁷ | — | passos até a entidade ser destruída sozinha (tiros, rastros, cauda da cobra) |
| `timers`    | `{"nome": passos}` | — | timers que começam a contar quando a entidade entra no jogo (até 4); ao zerar disparam o evento `{"timer": "nome"}` |
| `visible`   | booleano | `true` | `false` = não é desenhada (mas colide e roda regras); ações `hide`/`show` mudam |
| `active_in` | array de estados | todos | a entidade só **existe no jogo** nesses estados; fora deles fica parada, invisível e fora de colisões e eventos |

- **Sobrescrita é por componente inteiro.** `"shape"` na entidade substitui o
  `shape` do prefab inteiro (não mistura `color` de um com `rect` do outro);
  o mesmo vale para `tags`, `behaviors`, `text`, `sprite`, `collider` e `timers`.
- **Grade**: `{"id": "tijolo", "position": [40, 60], "grid": {"cols": 10, "rows": 2, "spacing": [80, 28]}}`
  cria 20 entidades com ids `"tijolo[coluna,linha]"` (a partir de 0: `tijolo[0,0]`,
  `tijolo[1,0]`… `tijolo[9,1]`), na posição `position + [coluna × dx, linha × dy]`,
  criadas linha por linha. Cada uma pode ser alvo pelo id.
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
Todos aceitam `"active_in": [estados]` nos parâmetros: só funcionam nesses estados.

| tipo | parâmetros | o que faz |
|------|-----------|-----------|
| `axis_move` | `up`, `down`, `left`, `right`: nomes de ação (pelo menos um); `speed` (obrigatório, px/s); `clamp_to_window`: booleano (padrão `false`) | a cada passo, `vx = (right − left) × speed` se `left` ou `right` foi dado; `vy = (down − up) × speed` se `up` ou `down` foi dado (eixo sem ação não é mexido; diagonal não é normalizada). Com `clamp_to_window`, o tamanho da entidade não passa das bordas |
| `bounce_window` | `sides`: array de `"left"`, `"right"`, `"top"`, `"bottom"` (padrão: as 4) | ao encostar numa dessas bordas, volta para dentro e a velocidade daquele eixo passa a apontar para dentro |
| `wrap_window` | nenhum (`{}`) | ao sair totalmente por um lado, reaparece do lado oposto |
| `destroy_offscreen` | nenhum (`{}`) | é destruída no passo em que fica totalmente fora da janela |

## Valores

Todo número de ação e de condição (marcado VALOR abaixo) pode ser um número
fixo ou **um** destes objetos, calculado na hora em que a ação roda:

| valor | resultado |
|-------|-----------|
| `5` | o número |
| `{"var": "tamanho"}` | valor da variável |
| `{"count": "tijolo"}` | quantas entidades vivas têm a tag (as criadas neste passo ainda não contam) |
| `{"random": [min, max]}` | real sorteado entre min e max |
| `{"random_int": [a, b]}` | inteiro sorteado de a até b, inclusive |
| `{"choice": [-1, 1]}` | um dos números da lista (1 a 8), sorteado |
| `{"prop": "vy", "of": "jogador"}` | propriedade de uma entidade: `x`, `y`, `vx`, `vy`, `rotation` ou `on_ground` (1/0). `of` é um id, ou `self`/`a`/`b`/`spawned` onde valem (não uma tag). Não existe `"jogador.y"` |

Todos os objetos aceitam `"mul"` e `"add"` opcionais: resultado = valor × mul + add.
Ex.: `{"var": "tamanho", "mul": 8}`; casa de grade de 20 px: `{"random_int": [0, 29], "mul": 20, "add": 10}`.
Não existe expressão em texto (`"x * 2"` é erro). Pares como `position`,
`velocity`, `by` são `[VALOR, VALOR]` (x é calculado antes de y).
Ação com alvo `{"tag"}` calcula o valor de novo para cada entidade (sorteia para cada uma).

## Estados

Com `"states": ["menu", "jogo", "fim"]` o jogo está sempre em um estado (começa no primeiro).

- `{"set_state": "fim"}` (ação) muda o estado **no fim do passo**; mudar para o estado atual não faz nada.
- `"active_in": [...]` em regra, entidade ou comportamento: só vale nesses estados.
  Use para menus e telas de fim: textos com `active_in`, regras de jogo com `"active_in": ["jogo"]`.
- `{"state": "jogo"}` (condição) e `{"enters_state": "jogo"}` (evento) leem o estado.
- `restart` volta ao estado inicial; `set_state` no mesmo passo vale depois do restart
  (`[{"restart": true}, {"set_state": "jogo"}]` reinicia já jogando).

## Regras

```json
{ "when": EVENTO, "if": [CONDIÇÃO, ...], "do": [AÇÃO, ...], "active_in": ["jogo"] }
```

`if` é opcional (até 8; todas precisam valer — não há "ou": escreva duas regras).
`do` tem de 1 a 16 ações, feitas em ordem. `active_in` é opcional (padrão: todos
os estados). As condições são conferidas no momento de cada disparo.

### Eventos (`when`)

| evento | dispara | entidades do evento |
|--------|---------|---------------------|
| `{"collision": ["tagA", "tagB"]}` | uma vez por passo para cada par sobreposto: `a` com tagA, `b` com tagB, `a ≠ b`, os dois com `collider` (encostar não conta). Com tagA = tagB, cada par uma vez só | `a`, `b` |
| `{"exits_window": "tag", "side": "left"}` | no passo em que uma entidade com a tag passa a estar **totalmente** fora da janela por esse lado. `side` (opcional, só aqui): `left`, `right`, `top`, `bottom` ou `any` (padrão) | `self` |
| `{"action_pressed": "nome"}` | no passo em que a ação passou de solta para apertada | — |
| `{"every_ticks": n}` | nos passos n, 2n, 3n… (contados desde o início ou o último `restart`); com `"since_state": true`, contados desde a entrada no estado atual | — |
| `{"start": true}` | no primeiro passo (e no primeiro depois de cada `restart`) | — |
| `{"timer": "nome"}` | no passo em que o timer `nome` de uma entidade chega a 0 (ver `timers` e `start_timer`) | `self` (a dona do timer) |
| `{"enters_state": "jogo"}` | no primeiro passo depois de entrar no estado (inclusive o inicial) | — |
| `{"action_held": "nome"}` | em **todo** passo em que a ação está segurada (empuxo, tiro contínuo) | — |

### Condições (`if`)

| condição | vale quando |
|----------|-------------|
| `{"var": "vidas", "lte": 0}` | a variável comparada com o VALOR |
| `{"var": "pontos", "gte": {"var": "recorde"}}` | variável com variável (qualquer VALOR serve) |
| `{"count": "tijolo", "eq": 0}` | quantas entidades vivas têm a tag, comparado com o VALOR |
| `{"state": "jogo"}` | o estado atual é esse (sem operador) |
| `{"action_held": "pular"}` | a ação está segurada neste passo (sem operador) |
| `{"on_ground": "jogador"}` | a entidade (com `body`) está no chão neste passo (sem operador). "No ar": `{"prop": "on_ground", "of": "jogador", "eq": 0}` |
| `{"prop": "y", "of": "jogador", "gt": 400}` | propriedade de **uma** entidade comparada com o VALOR (props abaixo) |

Operadores (exatamente um): `eq` (=), `ne` (≠), `lt` (<), `lte` (≤), `gt` (>), `gte` (≥).

### Alvos

| alvo | onde vale | quem é |
|------|-----------|--------|
| `"a"`, `"b"` | só em regras `collision` | as duas entidades que colidiram |
| `"self"` | só em regras `exits_window` e `timer` | a entidade que saiu / a dona do timer |
| `"spawned"` | depois de um `spawn` na mesma lista `do` | a entidade criada pelo último `spawn` (ainda não entrou no jogo, mas já pode ser mexida) |
| um `id` de `entities` | em qualquer regra | essa entidade, se ainda existir (senão a ação não faz nada) |
| `{"tag": "pedra"}` | em qualquer regra | **todas** as entidades vivas com a tag, em ordem de criação (zero ou mais) |

### Ações (`do`)

Cada ação é um objeto com **uma** chave, o tipo.

| ação | formato | o que faz |
|------|---------|-----------|
| `add_var` | `{"add_var": {"var": "pontos", "value": VALOR}}` | soma `value` à variável |
| `set_var` | `{"set_var": {"var": "pontos", "value": VALOR}}` | muda a variável para `value` |
| `destroy` | `{"destroy": ALVO}` | marca o alvo para sumir no fim do passo; ele não dispara mais eventos neste passo, mas continua valendo como alvo nas ações seguintes da mesma lista (ex.: `spawn` com `"at": "b"` depois de `destroy "b"`) |
| `spawn` | `{"spawn": {"prefab": "tiro", "at": ALVO}}` ou `{"spawn": {"prefab": "tiro", "position": [VALOR, VALOR]}}`; opcionais: `"offset": [VALOR, VALOR]`, `"random_offset": {"x": [min, max], "y": [min, max]}` (x e y opcionais), `"velocity": [VALOR, VALOR]`, `"lifetime": VALOR`, `"forward_speed": VALOR` e `"forward_offset": VALOR` (só com `at`: nasce à frente do `at` e com velocidade na direção da rotação dele — tiro de nave), ou `"free_cell": {"grid": [colunas, linhas], "cell": tamanho, "origin": [x, y], "avoid_tag": tag ou [tags]}` no lugar de `at`/`position` (sorteia uma casa da grade cujo centro não está dentro de nenhuma entidade com essas tags — comida do snake) | cria uma entidade do prefab na posição do alvo (uma em cada, se o alvo for `{"tag"}`) ou em `position`, mais `offset`, mais um sorteio de `random_offset`. `velocity` e `lifetime` substituem os do prefab (`lifetime` é arredondado para baixo, mínimo 1). Entra no fim do passo, com id `"<prefab>#<n>"` |
| `set_position` | `{"set_position": {"target": ALVO, "position": [VALOR, VALOR]}}` ou com `"free_cell"` (como em `spawn`) | move o alvo para a posição |
| `move` | `{"move": {"target": ALVO, "by": [VALOR, VALOR]}}` | soma `[dx, dy]` à posição (passo de grade: `{"var": "dx", "mul": 20}`) |
| `set_velocity` | `{"set_velocity": {"target": ALVO, "velocity": [VALOR, VALOR]}}` ou por eixo: `{"set_velocity": {"target": ALVO, "y": VALOR}}` | muda a velocidade (por eixo: o outro eixo não muda; pulo = `"y": -450`) |
| `add_velocity` | `{"add_velocity": {"target": ALVO, "by": [VALOR, VALOR]}}` ou por eixo `"x"`/`"y"` | soma à velocidade (para gravidade prefira `body`) |
| `rotate` | `{"rotate": {"target": ALVO, "by": VALOR}}` | soma graus à rotação |
| `set_rotation` | `{"set_rotation": {"target": ALVO, "angle": VALOR}}` | muda a rotação |
| `add_velocity_forward` | `{"add_velocity_forward": {"target": ALVO, "speed": VALOR, "max_speed": VALOR}}` | empuxo: soma `speed` na direção da rotação; com `max_speed` (opcional) a rapidez não passa do limite |
| `reflect` | `{"reflect": {"target": ALVO, "axis": "x"}}`; `axis`: `"x"`, `"y"` ou `"auto"`; opcional `"angle_from_offset": graus` (1–89) | em regra `collision` com alvo `a` ou `b`: empurra o alvo para fora da caixa do outro no eixo e faz a velocidade do eixo apontar para longe dele. `"auto"` escolhe o eixo de **menor sobreposição** (bateu de lado → x; em cima/embaixo → y). `angle_from_offset` (raquetes): mantém a rapidez e inclina a saída conforme onde bateu na caixa do outro: centro = reto, ponta = o ângulo máximo. Fora de colisão (ou com outro alvo): só inverte o sinal da velocidade do eixo; `"auto"` e o ângulo exigem `collision` + `a`/`b` |
| `random_velocity` | `{"random_velocity": {"target": ALVO, "x": [min, max], "y": [min, max]}}` | sorteia `vx` em [min, max] e depois `vy` (o mesmo que `set_velocity` com `{"random"}`) |
| `start_timer` | `{"start_timer": {"target": ALVO, "timer": "nome", "ticks": VALOR}}` | (re)começa o timer no alvo; daqui a `ticks` passos dispara `{"timer": "nome"}` com `self` = o alvo. É o jeito de **atrasar** ações. Até 4 timers por entidade |
| `set_state` | `{"set_state": "fim"}` | muda o estado no fim do passo |
| `hide`, `show` | `{"hide": ALVO}`, `{"show": ALVO}` | esconde / mostra (só o desenho; continua colidindo) |
| `restart` | `{"restart": true}` | no fim do passo, variáveis, entidades e estado voltam ao início da cena; o sorteio **não** volta (continua a sequência) |

**Ids de spawn**: `n` em `"<prefab>#<n>"` é um contador **único para a cena toda**
(não por prefab: `tiro#1`, `inimigo#2`, `tiro#3`…), que volta a 1 no `restart`.

## Ordem de um passo

Sempre a mesma, para o resultado ser reproduzível:

1. **Entrada**: quais ações estão apertadas; "pressed" = apertada agora e solta no passo anterior.
2. Para cada entidade **ativa no estado atual** e não congelada (`frozen_in`), em ordem de criação:
   a. `axis_move` define a velocidade;
   b. **movimento**: `posição += velocidade × (1 / tick_rate)`. Com `body`: gravidade em `vy`,
      anda em x e sai dos sólidos, anda em y e sai dos sólidos (`on_ground` se caiu em cima).
      Com `attach_to`: não anda (copia a posição da outra depois do passo 2);
   c. bordas: `clamp_to_window`, `bounce_window`, `wrap_window` (na ordem da lista `behaviors`);
   d. marca por quais lados ela passou a ficar totalmente fora; `destroy_offscreen` destrói;
   e. `lifetime` e timers contam 1: `lifetime` chegando a 0 destrói; timer chegando a 0 dispara `timer` neste passo.
3. **Regras**, na ordem da lista `rules`; dentro de cada regra, entidades em ordem de criação.
   Mudanças feitas por uma ação (`set_position`, `move`...) já valem para as regras seguintes do mesmo passo;
   `exits_window` causado por elas só aparece no passo seguinte.
4. **Fim do passo**: some quem foi destruído; entram as criadas por `spawn`, na ordem
   em que foram pedidas; se houve `restart`, a cena volta ao início; depois vale o `set_state`;
   presas (`attach_to`) e câmera são atualizadas.

Uma entidade criada com `lifetime: n` aparece em n estados seguidos e some no passo n depois de criada.
Limite: 1024 entidades vivas. Um `spawn` além disso é ignorado e aparece em
`runtime_errors` no estado (code `too_many`; o mesmo para `start_timer` numa entidade com 4 timers).

## Estado (`--dump-state`)

```json
{"format":"engine-state","version":2,"tick":120,"time":2,"scene_tick":120,"state":"jogo","state_tick":120,"vars":{"tamanho":4,"pontos":1},"entities":[
  {"id":"placar","position":[300,14],"velocity":[0,0],"layer":2,"tags":[],"text":{"value":"pontos 1","size":20,"color":[220,230,220,255]}},
  {"id":"aviso","position":[300,340],"velocity":[0,0],"layer":3,"tags":[],"text":{"value":"FIM!","size":30,"color":[255,220,90,255]},"active":false},
  {"id":"cauda#15","prefab":"cauda","position":[390,210],"velocity":[0,0],"layer":0,"tags":["cauda"],"shape":{"rect":[18,18],"color":[70,190,90,255]},"collider":{"box":[18,18]},"lifetime":32}
],"runtime_errors":[]}
```

- `tick`: passos desde o começo do programa; `scene_tick`: desde o início ou o último `restart`.
- `state` e `state_tick` (passos no estado atual) só aparecem se a cena tem `states`.
- `vars` na ordem de declaração; entidades vivas em ordem de criação, uma por linha.
- `id`, `position`, `velocity`, `layer` e `tags` sempre aparecem; os outros
  componentes só se a entidade os tem: `lifetime` (passos que faltam), `timers`
  (passos que faltam), `"visible":false`, `"active":false` (fora do estado atual).
  `text.value` já vem com as variáveis substituídas.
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
| `unknown_field`     | campo (ou tipo de comportamento, evento ou ação) que não existe nesse lugar; sugere o nome mais parecido ou, para campos inventados comuns (`follow`, `delay`, `hide`...), o recurso certo |
| `duplicate_key`     | a mesma chave duas vezes no mesmo objeto |
| `missing_field`     | campo obrigatório ausente (inclui: regra sem evento, condição sem operador) |
| `wrong_type`        | tipo errado (ex.: texto onde vai número), ou array com número errado de itens |
| `out_of_range`      | número fora da faixa do campo, infinito ou NaN |
| `not_integer`       | número com parte decimal onde vai inteiro |
| `invalid_value`     | valor do tipo certo mas não aceito (ex.: `format` errado, dois eventos numa regra, `rect` e `circle` juntos, `{` solto em texto, mínimo > máximo, `#` num nome, VALOR com dois tipos, `{"state"}` com operador) |
| `too_long`          | texto maior que o limite do campo |
| `empty_value`       | texto vazio onde é preciso um nome |
| `too_many`          | itens acima do máximo; também em `runtime_errors` do estado, quando um `spawn` ou `start_timer` passa do limite |
| `unknown_reference` | nome que não foi declarado: tecla, ação, variável, tag, prefab, sprite, estado, timer ou id; sugere o mais parecido |
| `wrong_context`     | `"a"`/`"b"` fora de regra `collision`, `"self"` fora de `exits_window`/`timer`, `"spawned"` sem `spawn` antes, `reflect` `"auto"`/`angle_from_offset` fora de colisão com `a`/`b`, ou `side` sem `exits_window` |
| `missing_collider`  | regra `collision` com uma tag que nenhuma entidade ou prefab com `collider` tem (a colisão nunca aconteceria) |
| `duplicate_id`      | `id` de entidade repetido (inclusive os gerados por `grid`) |
| `duplicate_value`   | a mesma tag, borda, estado, comportamento ou ação de replay repetida na mesma lista |
| `path_too_long`     | caminho da imagem, depois de juntar com a pasta da cena, passa de 255 caracteres |
| `unknown_action`    | ação desconhecida no `hold` de um replay; sugere a mais parecida |
| `image_load_failed` | a imagem existe mas não foi possível carregá-la (formato não suportado) |
| `file_write_failed` | não foi possível gravar o `--dump-state` ou o `--screenshot` |

## Linha de comando

- `engine cena.json --check` valida sem abrir janela. Com `--inputs`, valida também as entradas.
- `engine cena.json --frames N --dump-state -` roda N passos sem tela e imprime o estado.
- Com `--frames` (com ou sem `--screenshot`) e sem `--dump-state -`, a resposta de sucesso é
  `{"ok":true,"file":"cena.json","ticks":N,"screenshot":"quadro.png"}`.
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

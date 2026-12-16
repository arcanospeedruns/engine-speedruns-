# engine

Engine de jogos 2D pensada para ser programada por IA: o jogo inteiro (cena,
teclas, variáveis e lógica) é descrito num JSON de formato rígido, a engine
valida e aponta cada erro com o caminho exato do campo, e a simulação roda em
passos de tempo fixo (mesma entrada, mesmo resultado).

A lógica não é código: são **comportamentos prontos** (`axis_move`,
`bounce_window`...) e **regras** *quando evento, se condições, faça ações*,
todas em JSON estruturado. Por quê: uma linguagem pequena e fechada, com
validação antes de rodar e erros em formato fixo, é o que mais ajuda um modelo
de linguagem a acertar (é a ideia de VGDL e PuzzleScript). Toda referência
(tecla, ação, variável, tag, prefab, id) é conferida antes de o jogo rodar, com
sugestão do nome mais parecido.

Escrita em C com [raylib](https://www.raylib.com/). Gera executável nativo
(Windows, Mac, Linux) e também roda no navegador via WebAssembly.

## Estado atual (passo 4)

- Loop principal com tempo fixo (`tick_rate` passos por segundo).
- Formato de cena versão 2: ações nomeadas (teclas), variáveis, prefabs,
  componentes (forma, sprite, texto com `{variável}`, caixa de colisão, tags,
  camada, `lifetime`, timers, visibilidade), comportamentos e regras.
  Sorteio determinístico com `seed`.
- Estados de jogo (`menu`, `jogo`, `fim`...) com `active_in` em regras,
  entidades e comportamentos; grade de entidades (`grid`); alvos por tag e
  `spawned`; números vindos de variáveis, contagens e sorteios, sempre como
  objetos estruturados (`{"var": "x", "mul": 2}`), nunca como texto.
- Física de plataforma (`body` com gravidade, colliders sólidos, `on_ground`),
  câmera com rolagem, rotação e empuxo, entidades presas (`attach_to`), HUD
  (`screen_space`), congelar no fim (`frozen_in`), ação segurada, leitura de
  propriedades (`{"prop": "y", "of": "jogador"}`) e casa livre de grade.
- Cenas da versão 1 continuam funcionando (convertidas na leitura).
- Modo sem tela (headless), replay de entradas e estado final em JSON.
- Formato completo, compacto para colar no prompt de uma IA:
  [docs/formato-cena.md](docs/formato-cena.md).

## Compilar e rodar

Precisa de CMake 3.16+ e um compilador C. A raylib é baixada sozinha na
primeira build (precisa de internet e de `git`).

No Linux, instale antes as bibliotecas de janela:
`sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev`

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cd build
./engine scenes/pong.json           # no Windows: Release\engine.exe scenes\pong.json
./engine scenes/nave.json
./engine scenes/snake.json
./engine scenes/breakout.json
./engine scenes/plataforma.json
./engine scenes/asteroides.json
./engine scenes/exemplo.json        # cena da versão 1
```

- `pong.json`: W/S e setas movem as raquetes; R reinicia.
- `nave.json`: setas (ou A/D) movem, espaço atira.
- `snake.json`: setas (ou WASD) viram a cobra; R reinicia depois do fim.
- `breakout.json`: espaço começa, setas (ou A/D) movem a raquete; R reinicia no fim.
- `plataforma.json`: Enter começa, setas (ou A/D) andam, espaço/cima pula; pegue as moedas e chegue à bandeira.
- `asteroides.json`: Enter começa, esquerda/direita giram, cima acelera, espaço atira.
- `exemplo.json`: setas ou WASD movem a nave azul.

Esc fecha.

### Opções (o ciclo da IA)

```sh
./engine cena.json --check                                   # só valida, sem janela
./engine - --check < cena.json                               # cena pela entrada padrão
./engine cena.json --frames 120 --dump-state -               # roda 120 passos SEM TELA e imprime o estado
./engine cena.json --frames 120 --inputs jogada.json --dump-state estado.json  # com entradas gravadas (nomes de ação da cena)
./engine cena.json --frames 120 --screenshot quadro.png      # abre janela e salva o último quadro
```

- Toda resposta da engine é JSON em stdout (inclusive `--frames` com
  `--screenshot`: `{"ok":true,"file":...,"ticks":120,"screenshot":"quadro.png"}`;
  com `--dump-state -` a resposta é o próprio estado): `{"ok":true,...}` ou
  `{"ok":false,"errors":[{"path":"$.entities[0].positon","code":"unknown_field","message":"... você quis dizer \"position\"? ..."}]}`.
  O `code` é fixo (lista em [docs/formato-cena.md](docs/formato-cena.md#códigos-de-erro));
  a `message` explica em português.
- Código de saída: 0 = ok, 1 = erro na cena/entradas/arquivos, 2 = erro de uso
  (opção repetida, `--frames` inválido etc.).
- Com `--frames`, cada quadro avança exatamente um passo, sem depender do
  relógio. Sem `--screenshot` nem abre janela, então roda em milissegundos.
- `--inputs` lê um arquivo de entradas gravadas (formato em
  [docs/formato-cena.md](docs/formato-cena.md#entradas-gravadas---inputs)), para
  "jogar" sempre igual e conferir o resultado. Ele passa pelo mesmo validador da cena.
- A build desliga a fusão de operações de ponto flutuante (`-ffp-contract=off`)
  para o resultado sair igual em x86, ARM e WebAssembly.

### Testes

```sh
ctest --test-dir build
```

Cada teste roda a engine pelo script `tests/run_test.cmake` (`cmake -P`, igual
em qualquer sistema), que confere o código de saída **e** a saída.

- `tests/invalid/` (v1) e `tests/invalid_v2/` (o pong com um erro de
  propósito): o `.expect` ao lado tem uma expressão regular por linha
  (caminho, `code`, trecho da mensagem), e todas têm que aparecer na resposta.
- `tests/invalid_recursos/`: o mesmo, com o `snake.json` e um erro de
  propósito nos recursos de estados, timers, valores, alvos e grade.
- `tests/invalid_replay/` e `tests/invalid_replay_v2/`: o mesmo para arquivos de entradas.
- `tests/replay/` e `tests/golden/`: roda as cenas com entradas gravadas e
  confere o placar e as entidades no estado final (ex.: ninguém mexe no pong e
  a esquerda pontua até o passo 120; a cobra come e cresce; bate em si mesma
  e vai para o estado `fim`; uma jogada gravada zera os tijolos do breakout
  e vence), ou compara byte a byte com o arquivo
  guardado; outros testes rodam duas vezes e exigem saídas idênticas (determinismo).
- `tests/scenes/`: cenas auxiliares (ex.: limite de entidades vivas).
- Linha de comando: `--frames` inválido, opção repetida, cena pela entrada
  padrão, falha ao gravar o `--dump-state`.

### Navegador (WebAssembly)

Com o [Emscripten](https://emscripten.org/docs/getting_started/downloads.html) ativado:

```sh
emcmake cmake -B build-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-web
cd build-web && python3 -m http.server 8000
```

Abra http://localhost:8000/engine.html. As pastas `scenes/` e `assets/` vão
empacotadas no `engine.data`.

## Organização

| arquivo | o que faz |
|---------|-----------|
| `src/main.c` | argumentos, janela, loop de tempo fixo, teclado, desenho |
| `src/json_check.h`, `src/json_check.c` | validação comum de JSON: leitura do arquivo, chaves, tipos, faixas, sugestões, erros com `code` |
| `src/scene.h`, `src/scene.c` | estruturas da cena, partes comuns e a versão 1 (convertida para o modelo da v2) |
| `src/scene_v2.c` | leitura e validação da versão 2: ações, variáveis, prefabs, componentes, comportamentos, regras |
| `src/world.h`, `src/world.c` | o jogo rodando: passo da simulação, regras, spawn/destroy, estado em JSON |
| `src/keys.h`, `src/keys.c` | tabela de nomes de tecla aceitos |
| `src/rng.h` | sorteio determinístico (SplitMix64) |
| `src/replay.h`, `src/replay.c` | entradas gravadas tick a tick |
| `tests/` | script de teste, cenas e replays inválidos com o erro esperado, estado de referência |
| `scenes/` | cenas de exemplo |
| `assets/` | imagens |
| `third_party/cjson/` | leitor de JSON ([cJSON](https://github.com/DaveGamble/cJSON), licença MIT) |

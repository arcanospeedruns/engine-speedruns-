# engine

Engine de jogos 2D pensada para ser programada por IA: a cena é descrita num
JSON de formato rígido, a engine valida e aponta cada erro com o caminho exato
do campo, e a simulação roda em passos de tempo fixo (mesma entrada, mesmo
resultado).

Escrita em C com [raylib](https://www.raylib.com/). Gera executável nativo
(Windows, Mac, Linux) e também roda no navegador via WebAssembly.

## Estado atual (passo 1)

- Loop principal com tempo fixo (`tick_rate` passos por segundo).
- Janela, entrada pelo teclado (setas ou WASD) e desenho de sprites.
- Cena carregada de JSON, com validador de erros estruturados.
- Modo sem tela (headless), replay de entradas e estado final em JSON.
- Formato da cena: [docs/formato-cena.md](docs/formato-cena.md).

## Compilar e rodar

Precisa de CMake 3.16+ e um compilador C. A raylib é baixada sozinha na
primeira build (precisa de internet e de `git`).

No Linux, instale antes as bibliotecas de janela:
`sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev`

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cd build
./engine scenes/exemplo.json        # no Windows: Release\engine.exe scenes\exemplo.json
```

Setas ou WASD movem a nave azul. Esc fecha.

### Opções (o ciclo da IA)

```sh
./engine cena.json --check                                   # só valida, sem janela
./engine cena.json --frames 120 --dump-state -               # roda 120 passos SEM TELA e imprime o estado
./engine cena.json --frames 120 --inputs jogada.json --dump-state estado.json  # com entradas gravadas
./engine cena.json --frames 120 --screenshot quadro.png      # abre janela e salva o último quadro
```

- Toda resposta da engine é JSON em stdout: `{"ok":true,...}` ou
  `{"ok":false,"errors":[{"path":"$.entities[0].positon","message":"... você quis dizer \"position\"? ..."}]}`.
- Com `--frames`, cada quadro avança exatamente um passo, sem depender do
  relógio. Sem `--screenshot` nem abre janela, então roda em milissegundos.
- `--inputs` lê um arquivo de entradas gravadas (formato em `src/replay.h`),
  para "jogar" sempre igual e conferir o resultado.
- A build desliga a fusão de operações de ponto flutuante (`-ffp-contract=off`)
  para o resultado sair igual em x86, ARM e WebAssembly.

### Testes

```sh
ctest --test-dir build
```

Cada arquivo em `tests/invalid/` é uma cena errada de propósito; o `.expect`
ao lado diz qual erro a engine tem que apontar. `tests/replay/` confere o
replay e o determinismo do movimento.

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
| `src/main.c` | argumentos, janela, loop de tempo fixo, entrada, atualização e desenho |
| `src/scene.h`, `src/scene.c` | estruturas da cena, leitura e validação do JSON |
| `src/replay.h`, `src/replay.c` | entradas gravadas tick a tick |
| `tests/` | cenas inválidas com o erro esperado, e replays |
| `scenes/` | cenas de exemplo |
| `assets/` | imagens |
| `third_party/cjson/` | leitor de JSON ([cJSON](https://github.com/DaveGamble/cJSON), licença MIT) |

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
./engine - --check < cena.json                               # cena pela entrada padrão
./engine cena.json --frames 120 --dump-state -               # roda 120 passos SEM TELA e imprime o estado
./engine cena.json --frames 120 --inputs jogada.json --dump-state estado.json  # com entradas gravadas
./engine cena.json --frames 120 --screenshot quadro.png      # abre janela e salva o último quadro
```

- Toda resposta da engine é JSON em stdout: `{"ok":true,...}` ou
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

- `tests/invalid/`: cenas erradas de propósito; o `.expect` ao lado tem uma
  expressão regular por linha (caminho, `code`, trecho da mensagem), e todas
  têm que aparecer na resposta.
- `tests/invalid_replay/`: o mesmo para arquivos de entradas.
- `tests/replay/` e `tests/golden/`: roda o exemplo com entradas gravadas e
  compara o estado final byte a byte com o arquivo guardado; outro teste roda
  duas vezes e exige saídas idênticas (determinismo).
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
| `src/main.c` | argumentos, janela, loop de tempo fixo, entrada, atualização e desenho |
| `src/json_check.h`, `src/json_check.c` | validação comum de JSON: leitura do arquivo, chaves, tipos, faixas, erros com `code` |
| `src/scene.h`, `src/scene.c` | estruturas da cena e validação dos campos dela |
| `src/replay.h`, `src/replay.c` | entradas gravadas tick a tick |
| `tests/` | script de teste, cenas e replays inválidos com o erro esperado, estado de referência |
| `scenes/` | cenas de exemplo |
| `assets/` | imagens |
| `third_party/cjson/` | leitor de JSON ([cJSON](https://github.com/DaveGamble/cJSON), licença MIT) |

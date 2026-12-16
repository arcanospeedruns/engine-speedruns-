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

### Opções

```sh
./engine cena.json --check                              # só valida, sem janela
./engine cena.json --frames 120 --screenshot quadro.png # roda 120 passos e salva o último quadro
```

Com `--frames`, cada quadro avança exatamente um passo, sem depender da
velocidade do computador. É o modo para testes e para comparar execuções.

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
| `scenes/` | cenas de exemplo |
| `assets/` | imagens |
| `third_party/cjson/` | leitor de JSON ([cJSON](https://github.com/DaveGamble/cJSON), licença MIT) |

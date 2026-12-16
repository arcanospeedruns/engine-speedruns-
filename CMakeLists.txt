# Build da engine.
#
# Nativo (Windows, Mac, Linux):
#   cmake -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# Navegador (WebAssembly), com o Emscripten instalado e ativado:
#   emcmake cmake -B build-web -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-web
cmake_minimum_required(VERSION 3.16)
project(engine C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

# raylib: janela, entrada, texturas. Baixada automaticamente na primeira build.
include(FetchContent)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
if(EMSCRIPTEN)
    set(PLATFORM Web CACHE STRING "" FORCE)
endif()
FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(raylib)

add_executable(engine
    src/main.c
    src/scene.c
    src/replay.c
    src/json_check.c
    src/keys.c
    src/scene_v2.c
    src/world.c
    third_party/cjson/cJSON.c
)
target_include_directories(engine PRIVATE src third_party/cjson)
target_link_libraries(engine PRIVATE raylib)
if(NOT MSVC)
    target_link_libraries(engine PRIVATE m)
endif()

if(MSVC)
    target_compile_options(engine PRIVATE /W4)
else()
    # format-truncation: cortar mensagens longas com snprintf é intencional.
    target_compile_options(engine PRIVATE -Wall -Wextra -Wno-format-truncation)
    # Determinismo entre máquinas: proíbe o compilador de fundir a*b+c numa
    # instrução só (FMA), o que muda o arredondamento entre x86, ARM e wasm.
    target_compile_options(engine PRIVATE -ffp-contract=off -fno-fast-math)
endif()

if(APPLE)
    target_link_libraries(engine PRIVATE "-framework IOKit" "-framework Cocoa" "-framework OpenGL")
endif()

if(EMSCRIPTEN)
    # Gera engine.html + engine.js + engine.wasm + engine.data.
    # As pastas scenes/ e assets/ são empacotadas no engine.data.
    set(CMAKE_EXECUTABLE_SUFFIX ".html")
    target_compile_definitions(engine PRIVATE PLATFORM_WEB)
    target_link_options(engine PRIVATE
        -sUSE_GLFW=3
        -sALLOW_MEMORY_GROWTH=1
        # "SHELL:" impede o CMake de juntar os dois --preload-file repetidos.
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/scenes@/scenes"
        "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/assets@/assets"
    )
else()
    # Copia cenas e imagens para junto do executável, para rodar de dentro de build/.
    add_custom_command(TARGET engine POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/scenes $<TARGET_FILE_DIR:engine>/scenes
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:engine>/assets
    )
endif()

# Testes: `ctest --test-dir build`. Cada teste roda a engine pelo script
# tests/run_test.cmake (cmake -P, funciona em qualquer sistema), que confere
# o código de saída E o conteúdo da saída. Ver o cabeçalho do script.
if(NOT EMSCRIPTEN)
    enable_testing()
    set(T ${CMAKE_SOURCE_DIR}/tests)
    set(EXEMPLO ${CMAKE_SOURCE_DIR}/scenes/exemplo.json)
    set(PONG ${CMAKE_SOURCE_DIR}/scenes/pong.json)
    set(NAVE ${CMAKE_SOURCE_DIR}/scenes/nave.json)
    set(SNAKE ${CMAKE_SOURCE_DIR}/scenes/snake.json)
    set(BREAKOUT ${CMAKE_SOURCE_DIR}/scenes/breakout.json)

    # engine_test(nome ARGS a b c [EXPECT_RC n] [EXPECT_FILE f] [EXPECT_REGEX r]
    #             [GOLDEN f] [STDIN f] [WORKDIR d] [TWICE])
    function(engine_test name)
        cmake_parse_arguments(T "TWICE" "EXPECT_RC;EXPECT_FILE;EXPECT_REGEX;GOLDEN;STDIN;WORKDIR"
                              "ARGS" ${ARGN})
        string(REPLACE ";" "|" args "${T_ARGS}")
        set(defs -DENGINE=$<TARGET_FILE:engine> "-DARGS=${args}")
        foreach(opt EXPECT_RC EXPECT_FILE EXPECT_REGEX GOLDEN STDIN WORKDIR)
            if(DEFINED T_${opt})
                list(APPEND defs "-D${opt}=${T_${opt}}")
            endif()
        endforeach()
        if(T_TWICE)
            list(APPEND defs -DTWICE=1)
        endif()
        add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} ${defs} -P ${CMAKE_SOURCE_DIR}/tests/run_test.cmake)
    endfunction()

    engine_test(exemplo_valido ARGS ${EXEMPLO} --check EXPECT_REGEX "\"ok\":true")

    # Cenas erradas de propósito: tests/invalid/X.json com o erro esperado em
    # X.expect (uma expressão regular por linha, todas têm que aparecer).
    file(GLOB INVALID_SCENES ${T}/invalid/*.json)
    foreach(file ${INVALID_SCENES})
        get_filename_component(name ${file} NAME_WE)
        engine_test(invalido_${name} ARGS ${file} --check
                    EXPECT_RC 1 EXPECT_FILE ${T}/invalid/${name}.expect)
    endforeach()

    # Replays errados de propósito, mesmo esquema, em tests/invalid_replay/.
    file(GLOB INVALID_REPLAYS ${T}/invalid_replay/*.json)
    foreach(file ${INVALID_REPLAYS})
        get_filename_component(name ${file} NAME_WE)
        engine_test(replay_invalido_${name} ARGS ${EXEMPLO} --check --inputs ${file}
                    EXPECT_RC 1 EXPECT_FILE ${T}/invalid_replay/${name}.expect)
    endforeach()

    # Versão 2: mesmo esquema, cada cena é o pong com um erro de propósito.
    file(GLOB INVALID_V2 ${T}/invalid_v2/*.json)
    foreach(file ${INVALID_V2})
        get_filename_component(name ${file} NAME_WE)
        engine_test(invalido_v2_${name} ARGS ${file} --check
                    EXPECT_RC 1 EXPECT_FILE ${T}/invalid_v2/${name}.expect)
    endforeach()

    # Replays errados para o pong: os nomes de ação vêm de $.actions da cena.
    file(GLOB INVALID_REPLAYS_V2 ${T}/invalid_replay_v2/*.json)
    foreach(file ${INVALID_REPLAYS_V2})
        get_filename_component(name ${file} NAME_WE)
        engine_test(replay_invalido_v2_${name} ARGS ${PONG} --check --inputs ${file}
                    EXPECT_RC 1 EXPECT_FILE ${T}/invalid_replay_v2/${name}.expect)
    endforeach()

    # Replay: 30 passos para a direita a 240 px/s, a 60 passos/s = +120 px.
    engine_test(replay_move_direita
        ARGS ${EXEMPLO} --frames 30 --inputs ${T}/replay/direita.json --dump-state -
        EXPECT_REGEX "\"jogador\",\"position\":\\[520,300\\]")

    # Determinismo: duas execuções com a mesma entrada dão o mesmo estado,
    # byte a byte. "Golden": o estado tem que ser igual ao arquivo guardado;
    # se a simulação mudar de propósito, regrave o arquivo e revise a diferença.
    engine_test(determinismo
        ARGS ${EXEMPLO} --frames 100 --inputs ${T}/replay/direita.json --dump-state -
        TWICE)
    engine_test(golden_exemplo_direita
        ARGS ${EXEMPLO} --frames 100 --inputs ${T}/replay/direita.json --dump-state -
        GOLDEN ${T}/golden/exemplo_direita.estado.json)

    # Pong. Seed 7: a bola sai para a direita e, sem ninguém mexer, passa
    # pela raquete direita; a esquerda pontua antes do passo 120.
    engine_test(pong_valido ARGS ${PONG} --check
        EXPECT_REGEX "\"ok\":true,.*\"version\":2,\"entities\":5")
    engine_test(pong_ninguem_mexe ARGS ${PONG} --frames 120 --dump-state -
        EXPECT_REGEX "\"vars\":{\"pontos_esq\":1,\"pontos_dir\":0}")
    # A raquete direita sobe 30 passos, rebate a bola, e ninguém pontua.
    engine_test(pong_p2_defende ARGS ${PONG} --frames 120 --inputs ${T}/replay/pong_p2_defende.json --dump-state -
        EXPECT_REGEX "\"vars\":{\"pontos_esq\":0,\"pontos_dir\":0}.*\"id\":\"bola\",\"position\":\\[[0-9.]+,[0-9.]+\\],\"velocity\":\\[-260,")
    # Apertar "reiniciar" volta tudo ao início (placar e passo da cena).
    engine_test(pong_reinicia ARGS ${PONG} --frames 121 --inputs ${T}/replay/pong_reinicia.json --dump-state -
        EXPECT_REGEX "\"tick\":121,\"time\":[0-9.]+,\"scene_tick\":0,\"vars\":{\"pontos_esq\":0,\"pontos_dir\":0}")
    engine_test(determinismo_pong ARGS ${PONG} --frames 3000 --dump-state - TWICE)
    engine_test(golden_pong_p2_defende
        ARGS ${PONG} --frames 600 --inputs ${T}/replay/pong_p2_defende.json --dump-state -
        GOLDEN ${T}/golden/pong_p2_defende.estado.json)

    # Nave: tiros criados por spawn têm id estável ("tiro#N") e acertam inimigos.
    engine_test(nave_valida ARGS ${NAVE} --check EXPECT_REGEX "\"ok\":true")
    engine_test(nave_atira ARGS ${NAVE} --frames 300 --inputs ${T}/replay/nave_atira.json --dump-state -
        EXPECT_REGEX "\"pontos\":1,.*\"id\":\"tiro#44\",\"prefab\":\"tiro\"")
    engine_test(golden_nave_atira
        ARGS ${NAVE} --frames 300 --inputs ${T}/replay/nave_atira.json --dump-state -
        GOLDEN ${T}/golden/nave_atira.estado.json)

    # Recursos novos (estados, timers, valores, grade...): cada cena é o
    # snake.json com um erro de propósito, mesmo esquema de tests/invalid_v2.
    file(GLOB INVALID_RECURSOS ${T}/invalid_recursos/*.json)
    foreach(file ${INVALID_RECURSOS})
        get_filename_component(name ${file} NAME_WE)
        engine_test(invalido_recurso_${name} ARGS ${file} --check
                    EXPECT_RC 1 EXPECT_FILE ${T}/invalid_recursos/${name}.expect)
    endforeach()

    # Snake: cauda = segmentos com "lifetime" de {"var": "tamanho", "mul": 8}.
    # Sem ninguém mexer, a cabeça anda para a direita, come a comida (que
    # está na mesma linha) e a cobra cresce: 4 segmentos de cauda.
    engine_test(snake_valida ARGS ${SNAKE} --check EXPECT_REGEX "\"ok\":true")
    engine_test(snake_come_e_cresce ARGS ${SNAKE} --frames 120 --dump-state -
        EXPECT_REGEX "\"state\":\"jogo\".*\"tamanho\":4,\"pontos\":1.*\"id\":\"cauda#15\".*\"lifetime\":32")
    engine_test(golden_snake_come_e_cresce ARGS ${SNAKE} --frames 120 --dump-state -
        GOLDEN ${T}/golden/snake_come_e_cresce.estado.json)
    # Depois de comer, dá a volta (baixo, esquerda, cima) e bate na própria cauda.
    engine_test(snake_bate_em_si ARGS ${SNAKE} --frames 130 --inputs ${T}/replay/snake_bate_em_si.json --dump-state -
        EXPECT_REGEX "\"scene_tick\":130,\"state\":\"fim\",\"state_tick\":18,")
    # A mesma volta com a cobra curta (sem comer) não bate.
    engine_test(snake_curta_nao_bate ARGS ${SNAKE} --frames 60 --inputs ${T}/replay/snake_curta_volta.json --dump-state -
        EXPECT_REGEX "\"state\":\"jogo\".*\"id\":\"cabeca\",\"position\":\\[110,150\\]")

    # Breakout: grade de tijolos, reflect "auto" e com ângulo, count e estados.
    engine_test(breakout_valido ARGS ${BREAKOUT} --check EXPECT_REGEX "\"ok\":true,.*\"entities\":46")
    engine_test(breakout_menu_espera ARGS ${BREAKOUT} --frames 300 --dump-state -
        EXPECT_REGEX "\"state\":\"menu\".*\"id\":\"bola\",\"position\":\\[400,450\\],\"velocity\":\\[0,0\\]")
    # Jogada gravada que zera os 40 tijolos: count("tijolo") = 0 leva à vitória.
    engine_test(breakout_vence ARGS ${BREAKOUT} --frames 9400 --inputs ${T}/replay/breakout_vence.json --dump-state -
        EXPECT_REGEX "\"state\":\"vitoria\",\"state_tick\":6,\"vars\":{\"pontos\":400,\"vidas\":3}")
    engine_test(golden_breakout_vence
        ARGS ${BREAKOUT} --frames 9400 --inputs ${T}/replay/breakout_vence.json --dump-state -
        GOLDEN ${T}/golden/breakout_vence.estado.json)
    engine_test(breakout_perde ARGS ${BREAKOUT} --frames 2000 --inputs ${T}/replay/breakout_perde.json --dump-state -
        EXPECT_REGEX "\"state\":\"fim\".*\"vidas\":0")
    engine_test(determinismo_breakout ARGS ${BREAKOUT} --frames 3000 --inputs ${T}/replay/breakout_vence.json --dump-state - TWICE)

    # Timers, alvos "spawned" e {"tag"}, valores {"count"}/{"var"}, estados e lifetime.
    engine_test(golden_timers_e_alvos ARGS ${T}/scenes/timers_e_alvos.json --frames 40 --dump-state -
        GOLDEN ${T}/golden/timers_e_alvos.estado.json)

    # Física, câmera, rotação e valores {prop}: cada cena é o plataforma.json
    # com um erro de propósito, mesmo esquema de tests/invalid_v2.
    set(PLATAFORMA ${CMAKE_SOURCE_DIR}/scenes/plataforma.json)
    set(ASTEROIDES ${CMAKE_SOURCE_DIR}/scenes/asteroides.json)
    file(GLOB INVALID_FISICA ${T}/invalid_fisica/*.json)
    foreach(file ${INVALID_FISICA})
        get_filename_component(name ${file} NAME_WE)
        engine_test(invalido_fisica_${name} ARGS ${file} --check
                    EXPECT_RC 1 EXPECT_FILE ${T}/invalid_fisica/${name}.expect)
    endforeach()

    # Plataforma: gravidade, colisão sólida, on_ground, câmera que segue.
    engine_test(plataforma_valida ARGS ${PLATAFORMA} --check EXPECT_REGEX "\"ok\":true")
    # Jogada gravada: pega as 5 moedas e chega à bandeira.
    engine_test(plataforma_vence ARGS ${PLATAFORMA} --frames 700 --inputs ${T}/replay/plataforma_vence.json --dump-state -
        EXPECT_REGEX "\"state\":\"venceu\".*\"camera\":\\[1600,0\\],\"vars\":{\"moedas\":5")
    # Andar para a direita sem pular: cai no buraco e perde.
    engine_test(plataforma_cai ARGS ${PLATAFORMA} --frames 300 --inputs ${T}/replay/plataforma_cai.json --dump-state -
        EXPECT_REGEX "\"state\":\"perdeu\"")
    engine_test(determinismo_plataforma ARGS ${PLATAFORMA} --frames 700 --inputs ${T}/replay/plataforma_vence.json --dump-state - TWICE)
    engine_test(golden_plataforma_vence
        ARGS ${PLATAFORMA} --frames 700 --inputs ${T}/replay/plataforma_vence.json --dump-state -
        GOLDEN ${T}/golden/plataforma_vence.estado.json)

    # Asteroides: rotação, empuxo, tiro na direção da nave, wrap, divisão.
    engine_test(asteroides_valido ARGS ${ASTEROIDES} --check EXPECT_REGEX "\"ok\":true")
    engine_test(asteroides_atira ARGS ${ASTEROIDES} --frames 300 --inputs ${T}/replay/asteroides_atira.json --dump-state -
        EXPECT_REGEX "\"state\":\"jogo\".*\"vars\":{\"pontos\":230,\"vidas\":3")
    # Parada no meio, a nave é atingida e perde uma vida (fica invulnerável).
    engine_test(asteroides_parado ARGS ${ASTEROIDES} --frames 300 --inputs ${T}/replay/asteroides_parado.json --dump-state -
        EXPECT_REGEX "\"vidas\":2,\"onda\":1,\"invulneravel\":1")
    engine_test(determinismo_asteroides ARGS ${ASTEROIDES} --frames 3000 --inputs ${T}/replay/asteroides_atira.json --dump-state - TWICE)
    engine_test(golden_asteroides_atira
        ARGS ${ASTEROIDES} --frames 300 --inputs ${T}/replay/asteroides_atira.json --dump-state -
        GOLDEN ${T}/golden/asteroides_atira.estado.json)

    # Com --frames e sem --dump-state -, a resposta também é JSON.
    engine_test(frames_responde_ok ARGS ${EXEMPLO} --frames 5 EXPECT_REGEX "^{\"ok\":true,.*\"ticks\":5}")

    # Limite de entidades vivas: o spawn a mais é ignorado e o estado avisa.
    engine_test(limite_de_entidades ARGS ${T}/scenes/limite_de_entidades.json --frames 1030 --dump-state -
        EXPECT_REGEX "\"runtime_errors\":\\[{\"code\":\"too_many\",\"tick\":1025,\"count\":6")

    # Cena lida da entrada padrão ("-"); imagens relativas à pasta atual.
    engine_test(cena_pela_entrada_padrao ARGS - --check
        STDIN ${EXEMPLO} WORKDIR ${CMAKE_SOURCE_DIR}/scenes
        EXPECT_REGEX "\"ok\":true,\"file\":\"-\"")

    # Linha de comando: valores ruins e opções repetidas são erro de uso (2).
    engine_test(frames_com_lixo ARGS ${EXEMPLO} --frames 3abc EXPECT_RC 2 EXPECT_REGEX "--frames espera")
    engine_test(frames_grande_demais ARGS ${EXEMPLO} --frames 100000001 EXPECT_RC 2 EXPECT_REGEX "--frames espera")
    engine_test(frames_no_limite ARGS ${EXEMPLO} --frames 100000000 --check EXPECT_REGEX "\"ok\":true")
    engine_test(opcao_repetida ARGS ${EXEMPLO} --inputs ${T}/replay/direita.json --inputs ${T}/replay/direita.json
        EXPECT_RC 2 EXPECT_REGEX "--inputs repetida")
    engine_test(duas_cenas ARGS ${EXEMPLO} ${EXEMPLO} --check EXPECT_RC 2 EXPECT_REGEX "mais de um arquivo de cena")
    engine_test(cena_inexistente ARGS ${T}/nao_existe.json --check EXPECT_RC 1 EXPECT_REGEX "\"code\":\"file_not_found\"")
    engine_test(dump_sem_permissao ARGS ${EXEMPLO} --frames 1 --dump-state ${T}/pasta_que_nao_existe/estado.json
        EXPECT_RC 1 EXPECT_REGEX "\"code\":\"file_write_failed\"")
endif()

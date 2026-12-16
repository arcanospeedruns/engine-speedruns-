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

# Testes: `ctest --test-dir build`. Cada cena em tests/invalid/ tem que ser
# rejeitada com o erro esperado (o "path" escrito no nome do teste).
if(NOT EMSCRIPTEN)
    enable_testing()
    add_test(NAME exemplo_valido COMMAND engine ${CMAKE_SOURCE_DIR}/scenes/exemplo.json --check)
    file(GLOB INVALID_SCENES ${CMAKE_SOURCE_DIR}/tests/invalid/*.json)
    foreach(scene ${INVALID_SCENES})
        get_filename_component(name ${scene} NAME_WE)
        file(READ ${CMAKE_SOURCE_DIR}/tests/invalid/${name}.expect expected)
        string(STRIP "${expected}" expected)
        add_test(NAME invalido_${name} COMMAND engine ${scene} --check)
        set_tests_properties(invalido_${name} PROPERTIES
            PASS_REGULAR_EXPRESSION "${expected}"
            FAIL_REGULAR_EXPRESSION "\"ok\":true")
    endforeach()
    # Replay: 30 passos para a direita a 240 px/s, a 60 passos/s = +120 px.
    add_test(NAME replay_move_direita COMMAND engine ${CMAKE_SOURCE_DIR}/scenes/exemplo.json
        --frames 30 --inputs ${CMAKE_SOURCE_DIR}/tests/replay/direita.json --dump-state -)
    set_tests_properties(replay_move_direita PROPERTIES
        PASS_REGULAR_EXPRESSION "\"jogador\",\"position\":\\[520,300\\]")
endif()

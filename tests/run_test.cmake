# run_test.cmake — roda a engine uma vez e confere o resultado.
#
# Roda com `cmake -P`, então funciona igual em Windows, Mac e Linux sem
# depender de shell. Usado pelo CMakeLists.txt; também dá para chamar à mão:
#   cmake -DENGINE=build/engine "-DARGS=scenes/exemplo.json|--check" -P tests/run_test.cmake
#
# Variáveis (passadas com -D):
#   ENGINE       caminho do executável (obrigatório)
#   ARGS         argumentos separados por "|" (o ";" das listas do CMake
#                se perderia no caminho até aqui)
#   WORKDIR      pasta onde rodar (opcional)
#   STDIN        arquivo ligado à entrada padrão (opcional)
#   EXPECT_RC    código de saída esperado (padrão 0)
#   EXPECT_FILE  arquivo com uma expressão regular por linha; TODAS têm que
#                aparecer na saída (stdout seguido de stderr)
#   EXPECT_REGEX uma expressão regular, mesmo uso (para casos curtos)
#   GOLDEN       arquivo cujo conteúdo tem que ser IGUAL ao stdout, byte a byte
#   TWICE        se ligado, roda duas vezes e exige stdout idêntico
#                (determinismo: mesma entrada, mesmo resultado)
cmake_minimum_required(VERSION 3.16)

if(NOT ENGINE)
    message(FATAL_ERROR "faltou -DENGINE=caminho/do/executavel")
endif()
if(NOT DEFINED EXPECT_RC)
    set(EXPECT_RC 0)
endif()
string(REPLACE "|" ";" arg_list "${ARGS}")

set(extra)
if(WORKDIR)
    list(APPEND extra WORKING_DIRECTORY "${WORKDIR}")
endif()
if(STDIN)
    list(APPEND extra INPUT_FILE "${STDIN}")
endif()

# Roda a engine e guarda código de saída, stdout e stderr nas variáveis
# <prefixo>_rc, <prefixo>_out e <prefixo>_err.
macro(run_engine prefix)
    execute_process(COMMAND "${ENGINE}" ${arg_list} ${extra}
        RESULT_VARIABLE ${prefix}_rc
        OUTPUT_VARIABLE ${prefix}_out
        ERROR_VARIABLE ${prefix}_err)
    # Windows escreve "\r\n" em modo texto; a comparação ignora essa diferença.
    string(REPLACE "\r\n" "\n" ${prefix}_out "${${prefix}_out}")
endmacro()

run_engine(first)
set(output "${first_out}${first_err}")

function(fail why)
    message(FATAL_ERROR "FALHOU: ${why}\n"
        "comando: ${ENGINE} ${ARGS}\n"
        "código de saída: ${first_rc}\n"
        "--- stdout ---\n${first_out}\n--- stderr ---\n${first_err}")
endfunction()

if(NOT "${first_rc}" STREQUAL "${EXPECT_RC}")
    fail("código de saída esperado ${EXPECT_RC}")
endif()

# Confere uma expressão regular contra a saída.
function(expect_match regex)
    string(REGEX MATCH "${regex}" found "${output}")
    if("${found}" STREQUAL "")
        fail("a saída não contém /${regex}/")
    endif()
endfunction()

if(EXPECT_REGEX)
    expect_match("${EXPECT_REGEX}")
endif()

if(EXPECT_FILE)
    file(READ "${EXPECT_FILE}" text)
    string(REPLACE "\r\n" "\n" text "${text}")
    # Percorre linha a linha sem usar listas do CMake: expressões regulares
    # têm "[" e ";", que confundiriam a divisão de listas.
    while(NOT "${text}" STREQUAL "")
        string(FIND "${text}" "\n" nl)
        if(nl EQUAL -1)
            set(line "${text}")
            set(text "")
        else()
            string(SUBSTRING "${text}" 0 ${nl} line)
            math(EXPR next "${nl} + 1")
            string(SUBSTRING "${text}" ${next} -1 text)
        endif()
        string(STRIP "${line}" line)
        if(NOT "${line}" STREQUAL "")
            expect_match("${line}")
        endif()
    endwhile()
endif()

if(GOLDEN)
    file(READ "${GOLDEN}" golden)
    string(REPLACE "\r\n" "\n" golden "${golden}")
    if(NOT "${first_out}" STREQUAL "${golden}")
        fail("stdout diferente do arquivo de referência ${GOLDEN}\n--- esperado ---\n${golden}")
    endif()
endif()

if(TWICE)
    run_engine(second)
    if(NOT "${second_rc}" STREQUAL "${first_rc}" OR NOT "${second_out}" STREQUAL "${first_out}")
        fail("a segunda execução deu resultado diferente\n--- stdout da segunda ---\n${second_out}")
    endif()
endif()

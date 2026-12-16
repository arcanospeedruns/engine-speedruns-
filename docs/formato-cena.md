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
  {"path":"$.entities[0].positon","code":"unknown_field","message":"campo desconhecido; você quis dizer \"position\"? Campos aceitos aqui: id, sprite, position, velocity, scale, rotation, tint, input"}
],"truncated":false}
```

- `path` aponta exatamente o campo com problema (`$` é a raiz).
- `code` é o tipo do erro, um identificador fixo em inglês (tabela abaixo).
  Programas devem decidir pelo `code`; a `message` é para leitura, em
  português, e pode mudar de redação.
- Todos os erros aparecem de uma vez, não só o primeiro (até 32; `truncated` avisa se houve mais).
- Chave repetida no mesmo objeto é erro (o JSON aceitaria, mas só a primeira valeria).
- Números infinitos ou fora da faixa de cada campo são erro.
- Texto depois do fim do JSON é erro; JSON quebrado informa linha e coluna.
- O arquivo de entradas gravadas (`--inputs`, abaixo) segue as mesmas regras e o mesmo formato de erro.

### Códigos de erro

| `code` | quando acontece |
|--------|-----------------|
| `file_not_found`    | o arquivo (cena, entradas ou imagem de um sprite) não existe ou não abre |
| `file_read_failed`  | o arquivo abriu mas não deu para ler (ex.: é uma pasta) |
| `invalid_json`      | sintaxe JSON quebrada, texto depois do fim ou byte nulo; a mensagem traz linha e coluna |
| `unknown_field`     | campo que não existe nesse lugar; sugere o nome mais parecido |
| `duplicate_key`     | a mesma chave duas vezes no mesmo objeto |
| `missing_field`     | campo obrigatório ausente |
| `wrong_type`        | tipo errado (ex.: texto onde vai número), ou array com número errado de itens |
| `out_of_range`      | número fora da faixa do campo, infinito ou NaN |
| `not_integer`       | número com parte decimal onde vai inteiro |
| `invalid_value`     | valor do tipo certo mas não aceito (ex.: `format` diferente do esperado) |
| `too_long`          | texto maior que o limite do campo |
| `empty_value`       | texto vazio onde é preciso um nome (`id`, nome de sprite) |
| `too_many`          | sprites, entidades ou segmentos acima do máximo |
| `unknown_reference` | referência a algo não declarado (ex.: sprite que não está em `sprites`) |
| `duplicate_id`      | `id` de entidade repetido |
| `path_too_long`     | caminho da imagem, depois de juntar com a pasta da cena, passa de 255 caracteres |
| `unknown_action`    | ação desconhecida no `hold` de um replay |
| `duplicate_value`   | a mesma ação duas vezes no mesmo `hold` |
| `image_load_failed` | a imagem existe mas não foi possível carregá-la (formato não suportado) |
| `file_write_failed` | não foi possível gravar o `--dump-state` ou o `--screenshot` |

## Entradas gravadas (`--inputs`)

```json
{
  "format": "engine-inputs",
  "version": 1,
  "segments": [
    { "ticks": 30, "hold": ["right"] },
    { "ticks": 10, "hold": [] },
    { "ticks": 20, "hold": ["up", "left"] }
  ]
}
```

| campo | tipo | descrição |
|-------|------|-----------|
| `format`   | texto | sempre `"engine-inputs"` |
| `version`  | inteiro | sempre `1` |
| `segments` | array (até 4096) | cada segmento segura as ações de `hold` por `ticks` passos (inteiro 1–10000000) |

Ações válidas: `left`, `right`, `up`, `down`, cada uma no máximo uma vez por
segmento. Depois do último segmento nenhuma ação fica apertada.

## Linha de comando

- `engine cena.json --check` valida sem abrir janela. Com `--inputs`, valida também as entradas.
- No lugar de `cena.json`, `-` lê a cena da entrada padrão; aí caminhos de imagem relativos
  valem a partir da pasta atual.
- Código de saída: `0` = ok; `1` = erro na cena, nas entradas ou ao gravar arquivos (detalhes
  no JSON em stdout); `2` = erro de uso da linha de comando (texto em stderr), por exemplo
  opção repetida, dois arquivos de cena, ou `--frames` que não é inteiro de 1 a 100000000.
- Avisos da raylib vão para stderr, para não misturar com o JSON de stdout.

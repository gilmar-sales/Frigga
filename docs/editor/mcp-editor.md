# MCP local do Editor

O Frigga Editor expõe um endpoint MCP local para permitir que o Cursor,
o OpenCode e outros clientes MCP
inspecione e ajuste o projeto através de ferramentas controladas. O desenho é
local-only: o cliente inicia o bridge via stdio e o bridge conversa com uma
instância do Editor por um socket TCP restrito a `127.0.0.1`.

## Uso

1. Compile o Editor.
2. Configure o MCP do workspace com `.cursor/mcp.json` (Cursor) ou
   `opencode.json` (OpenCode) — ambos usam o mesmo bridge stdio.
3. Inicie `Editor` e abra um projeto (ou `Editor --project <pasta ou frigga.project>`).
4. Use as ferramentas MCP; o bridge sobe sem o Editor e conecta sob demanda.

O Editor grava temporariamente o endpoint autenticado em
`/tmp/frigga-editor-mcp.endpoint`. O bridge lê o arquivo na primeira tool call
(e de novo após uma queda de conexão) e usa o token de sessão gerado pelo
Editor. O arquivo é removido ao encerrar o Editor.

## Projetos Frigga

Ao criar, migrar ou abrir um projeto, o Editor grava:

- `.cursor/mcp.json` — aponta o bridge para
  `${workspaceFolder}/tools/frigga-mcp/server.py` (Cursor / Claude Code)
- `opencode.json` — mesmo bridge no formato do OpenCode
  (`"mcp": { "frigga-editor": { "type": "local", "command": [...] } }`).
  O arquivo é **mesclado, nunca sobrescrito**: chaves do usuário
  (`model`, outros servidores, permissões) são preservadas; só a entrada
  `frigga-editor` é inserida quando falta.
- `tools/frigga-mcp/{server.py,transports.py}` — cópia do bridge empacotado no
  SDK (`Sdk/tools/frigga-mcp`)

Assim o Cursor pode abrir a pasta do jogo como workspace e falar com o Editor
em execução, sem precisar do repositório do engine.

Fechar e reabrir o Editor **não** exige reiniciar o MCP no cliente: o bridge
reconecta automaticamente no próximo `tools/call`. Só é preciso reiniciar o
servidor MCP se o processo do bridge cair ou se `.cursor/mcp.json` /
`opencode.json` mudar.

No Windows, o mesmo protocolo usa loopback TCP; o caminho do endpoint segue a
área temporária do sistema.

## Ferramentas disponíveis

- `project.inspect`
- `scene.inspect`
- `scene.open`
- `scene.create`
- `scene.replace_snapshot`
- `scene.save`
- `input.inspect`
- `input.replace` (writes `input.json` and applies bindings; `dry_run`)
- `assets.list`
- `assets.validate`
- `assets.cook`
- A resposta de `runtime.*` separa `paused` (pause do Editor) de `gamePaused` (pause do
  próprio jogo, `SceneSimulationState::SetGamePaused`); `input.simulate` funciona com o segundo.
- `runtime.start` (`profile` grava uma trace da sessão até o `runtime.stop`), `runtime.stop`,
  `runtime.status`
- `modules.list`
- `modules.create` (scaffolds `Modules/<id>/`, updates `frigga.project` + CMake; `dry_run`)
- `modules.build` (async cmake; optional `target`; `dry_run`)
- `modules.reload`
- `modules.set_enabled`
- `logs.recent` (últimas entradas do log do Editor; filtros `lines`, `level` e `contains`)
- `render.stats` (contadores das sombras virtuais nos últimos `frames`, tempos de GPU por
  estágio e o resultado do CPU culling em `cpu_culling`; `samples` inclui uma linha por frame)
- `profiler.summary` (visão geral de uma trace: percentis do tempo de quadro, quadros mais lentos,
  carga das threads e escopos com mais tempo próprio; lista as traces disponíveis)
- `profiler.frame` (um quadro, por `frame` ou por `rank` entre os mais lentos: árvore de escopos
  por thread e escopos acima da média; filtros `min_ms`, `max_depth` e `top`)
- `profiler.scope` (percentis e piores ocorrências de um sistema ou query, por `name`)
- `render.debug_view` (`Shadows`, `Normal`, ...; `None` volta à imagem normal; não altera as
  preferências)
- `viewport.capture` (imagem PNG do viewport ativo, sem os painéis; `max_width`)
- `input.simulate` (só em Play: força `axes` e segura `actions` por `frames` frames)
- `editor.invoke` com ações allowlisted (`save_scene`, `play`, `stop`,
  `validate_assets`, `build_modules`, `reload_modules`, `create_module`)

Operações de edição são executadas na thread principal do Editor no ponto
seguro do frame. O bridge não executa shell, não grava diretamente arquivos
do projeto e não aceita caminhos fora da raiz do projeto. `scene.create`,
`assets.cook`, `modules.create`, `modules.build`, `modules.set_enabled` e
`input.replace` aceitam `dry_run`.

`input.inspect` devolve o mapa ao vivo do host (`Input::GetBindings`), que
reflete o que o Play mode usa após abrir o projeto ou após um replace.

`modules.create` só gera o stub `FRI_MODULE` vazio — o código de systems /
components ainda é escrito no projeto (ou pelo agente) depois do scaffold.

## Depurar um problema visual

Exemplo: sombras que falham ao girar a câmera.

1. `runtime.start`.
2. `input.simulate` com `{"axes": {"LookX": 3}, "frames": 300}`. A chamada retorna na hora; o
   valor é o que `Input::GetAxis` devolve em cada frame.
3. Depois do giro, `render.stats` com `{"frames": 300}`. `frames_with_failed_allocations` maior
   que zero indica páginas de sombra faltando; `lod_bias_max` acima de zero indica que o Freya
   reduziu a resolução das sombras para caber no pool.
4. `render.debug_view` com `Shadows` isola o termo de sombra no viewport, e `viewport.capture`
   devolve a imagem. Capturas durante o giro mostram defeitos que somem com a câmera parada.

## Depurar um problema de desempenho

1. `runtime.start` com `{"profile": true}`, reproduza o problema (`input.simulate` ajuda) e
   `runtime.stop`.
2. `profiler.summary` mostra se o problema é constante (`p50` alto) ou são picos (`p99` e `max`
   longe do `p50`), e quais quadros foram os mais lentos.
3. `profiler.frame` com o índice do quadro: `slower_than_average` lista o que custou mais do que
   no quadro médio.
4. `profiler.scope` com o nome do escopo suspeito mostra se ele é sempre lento ou só às vezes, em
   qual thread roda e quem o chamou.

Os tempos são em milissegundos. A duração de um quadro vai até o início do seguinte;
`ecs_update_ms` é a parte dos pipelines do Freyr e `outside_ecs_ms` é o resto (renderização, UI e
esperas). Os tempos dos escopos somam todas as threads. As ferramentas usam a trace mais recente
do diretório do Editor; `trace` escolhe outra pelo nome do arquivo, inclusive a que estiver aberta
no painel **Profiler**.

## Transporte futuro

As ferramentas não dependem de stdio. O bridge possui os contratos
`McpTransport` e `StreamableHttpMcpTransport`, e o dispatcher é separado do
transporte. Uma implementação futura de Streamable HTTP poderá substituir o
transporte sem duplicar handlers, validações ou integração com
`EditorControlService`.

O Streamable HTTP não está habilitado nesta versão; não há porta de rede
externamente exposta.

## Diagnóstico

Falhas de conexão normalmente indicam que o Editor ainda não foi iniciado, que
o endpoint expirou ou que outra instância substituiu o endpoint temporário.
Com o Editor fechado, as tool calls falham com erro claro; ao reabrir o Editor,
a próxima chamada reconecta sem reload do MCP. Consulte `frigga.log` e
`frigga-crash.log` para diagnóstico do Editor.

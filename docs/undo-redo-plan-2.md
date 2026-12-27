# Plano 2: restante do undo/redo

Continua `docs/undo-redo-plan.md` (fases 1 a 4 prontas, commit `e55c478`). Valem as mesmas regras.
`History/` não usa ImGui; edições em Play não entram no histórico; uma ação = uma entrada.

## Fase A: componentes (inspector, adicionar, remover, colar)
Não instrumentar widget por widget. Usar um rastreador único:
- `ComponentStateCommand`: `{handle, kind, antes, depois}`, onde cada lado é o JSON do componente ou vazio (componente ausente). Base: `SceneSerializer::CopyComponent` / `PasteComponent`; a remoção é por `kind`.
- `ComponentTracker` (headless): guarda a linha de base dos componentes das entidades selecionadas. Com `commit()` compara com o estado atual e empurra um comando composto (uma entrada).
- O editor chama `commit()` quando a interação termina (nenhum item ImGui ativo), nunca durante um arrasto. A linha de base é refeita, sem gerar entrada, quando muda a seleção ou a cena, e depois de undo/redo ou de outro comando (gizmo, reparent, rename).
- **Primeiro passo:** listar os componentes que `CopyComponent` não cobre (conferir áudio, terreno, post process, junta, navegação). Para cada um, adicionar o `kind` com teste de ida e volta, ou registrar como não coberto. `TransformComponent` alterado pelo gizmo não pode gerar duas entradas.
- Conferir os efeitos colaterais: material, animator (inclui o grafo), câmera primária (afeta outra entidade), rigid body.
- Componentes de usuário (`user:<typeId>`) entram pelo mesmo caminho.

## Fase B: material e layers
- Material atribuído por arrasto ou pela biblioteca (`ResourcesLayer::assignMaterialToSelection`).
- Layers: atribuir, remover, criar, renomear e excluir (`HierarchyLayer::processPendingLayers` e o diálogo de layer).

## Fase C: terreno na pilha principal
- Cada entrada de `TerrainHistory` (`Viewport/TerrainTools.hpp`) vira um `ICommand` no `CommandHistory`; Ctrl+Z passa a ter uma ordem única, inclusive esculpindo.
- Os botões Undo/Redo do `TerrainPanel` passam a usar a pilha principal.
- Manter o limite de memória (256 MB) e adaptar `TerrainToolsSpec` sem enfraquecer os casos.

## Fase D: edições via MCP
`scene_update_component`, `scene_delete_entity` e `scene_replace_snapshot` (`Mcp/EditorMcpService.cpp`) passam pelo histórico. Se o snapshot inteiro não puder ser desfeito com segurança, chamar `Clear()` e registrar.

## Fase E: editores de documento
Pilha própria por documento (snapshot do rascunho antes/depois), com Ctrl+Z quando o painel tem foco, limpa ao trocar de documento: `InputMapLayer`, `AudioBanksLayer`, `AnimationMasksLayer`, `AnimationTimelineLayer`.
Um Ctrl+Z nesses painéis não pode desfazer também algo na cena.

## Fase F: limite
Elevar `CommandHistory::kCapacity` de 64 para 256.

## Fora do escopo
Operações de arquivo (criar, mover, excluir asset), preferências, configurações do projeto, layout de pipelines, painel com a lista do histórico.

## Verificação
Teste para cada comando novo (undo, redo, entidade recriada). A cada fase:
`cmake --build build --target FriggaTests Editor` e `ctest --test-dir build --output-on-failure`.

# Plano: integração do undo/redo no editor

## Situação atual
- `src/Editor/History/CommandHistory.{hpp,cpp}`: `ICommand`, `EntityRemap`, `CommandHistory` (64 entradas).
- `DeleteEntitiesCommand` é o único comando.
- O `CommandHistory` é um membro de `HierarchyLayer`; Ctrl+Z / Ctrl+Y só funcionam com a hierarquia focada.
- `History/` compila em `FriggaEditorServices`: **sem ImGui**, testado em `test/Editor/CommandHistorySpec.cpp`.

## Regras para todas as fases
- Edições só entram no histórico fora do Play (`SceneSimulationState::IsPlaying()`).
- Comandos guardam `fr::EntityHandle` e resolvem pelo `EntityRemap`, nunca ids crus.
- O comando é empurrado **depois** da mutação. `Undo`/`Redo` retornam `false` sem alterar nada se uma entidade não existir mais.
- Uma ação do usuário = uma entrada (arrasto, multi-seleção).
- Ação sem mudança real não gera entrada.
- O Freyr adia `CreateEntity`/`AddComponents`: fazer o flush (ver `fg::TransformUtil::Flush`) ou capturar no processamento pendente, fora do desenho da UI.
- Seguir `.clang-format`. Não fazer commit.

## Fase 1: histórico compartilhado
1. Registrar `CommandHistory` como singleton no DI (`App/Main.cpp`) e injetá-lo em `HierarchyLayer` (e depois em quem mais precisar). Manter o `Clear()` no `SceneUnloading`.
2. Atalhos também no viewport (`Panels/EditorLayer.cpp`), respeitando o esculpir de terreno e `WantTextInput`. O passo continua sendo aplicado em um ponto só, fora do desenho da UI.
3. Em `processPendingHistory`, trocar `mSelection->Clear()` por manter as entidades ainda vivas.

## Fase 2: transformações
1. `TransformCommand`: lista de `{handle, antes, depois}` com o `TransformComponent` local.
2. Gizmo (`EditorLayer::drawGizmos`): capturar o "antes" no primeiro frame de `ImGuizmo::IsUsing()`, antes de `SetWorldMatrix`; empurrar quando o arrasto terminar, inclusive se o gizmo sumir no meio (seleção mudou).

## Fase 3: criar e duplicar
1. `CreateEntitiesCommand`: `Undo` remove e `Redo` restaura, reaproveitando a captura do `DeleteEntitiesCommand` sem duplicar código.
2. Ligar em `processPendingDuplicate`, `HierarchyEntityFactory.cpp` e nas instanciações de `ResourcesLayer.cpp` (modelo, prefab, arrastar para o viewport).

## Fase 4: hierarquia e nome
1. `ReparentCommand`: pai e transform local antes/depois (`processPendingEntityParents`).
2. Renomear entidade.

## Fase 5: componentes
1. `ComponentCommand<T>`: `std::optional<T>` antes/depois, cobrindo adicionar, remover e editar.
2. Ligar nos menus de adicionar componente, nos botões de remover e nas edições de `HierarchyInspectors.cpp` e `NavigationInspector.cpp`. Para arrastos em sliders: capturar em `IsItemActivated`, empurrar em `IsItemDeactivatedAfterEdit`.
3. Componentes com efeitos colaterais (terreno, material, animator, câmera): conferir a restauração antes de ligar; se não for segura, deixar de fora e registrar.

## Fora do escopo
Pincel de terreno (pilha própria), operações de arquivo/asset, edições via MCP, componentes de usuário, painéis de animação/áudio/pipelines, painel de lista do histórico, aumento do limite de 64.

## Verificação
- Teste em `test/Editor/CommandHistorySpec.cpp` para cada comando novo: undo, redo, e undo após a entidade ter sido recriada.
- `cmake --build build --target FriggaTests Editor`
- `ctest --test-dir build -R CommandHistory --output-on-failure` a cada fase e a suíte inteira no final.

# Sistema de terrenos e edição de mapas do Frigga

**Estado** — Protótipo de escultura integrado à seleção de entidades no editor. A cena e os prefabs v11 guardam o campo opcional `terrainHeights` com 65 × 65 amostras. Documentos anteriores continuam válidos sem esse campo. O asset separado para mapas grandes faz parte da evolução planejada.

### Como experimentar o protótipo

1. Use **Entity → Create Terrain** ou selecione uma entidade existente e use **Component → Add Component → Terrain**.
2. Selecione a entidade na hierarquia ou clique em sua grade no viewport. Arraste para elevar o relevo e use Shift ao arrastar para rebaixar. Ctrl + clique permite selecionar outro objeto.
3. No Inspector, ajuste raio e intensidade. Desative **Sculpt in viewport** para transformar a entidade. Undo e Redo mantêm até 64 estados durante a seleção. Salve a cena normalmente.
4. Para transferir alturas, use **Import RAW16** ou **Export RAW16**. O arquivo sem cabeçalho tem 65 × 65 amostras em ordem de linhas Z, X variando mais rápido, com inteiros sem sinal de 16 bits little-endian. A altura em metros é `(valor - 32768) / 2048`. O máximo de 16 m é arredondado para 15,9995 m na exportação.

O painel desenha a prévia com ImGui. A integração de meshes editáveis ao viewport ainda depende de um caminho de atualização no Freya. Na versão local, `MeshPool::Destroy` recicla o registro e retém a geometria nos buffers. Evitar criar uma nova mesh a cada movimento do pincel. A colisão ainda precisa ser ligada ao ciclo de vida das entidades da cena.

O objetivo é criar e editar mapas 3D no editor ImGui, salvar o resultado como parte do projeto e usar o mesmo terreno no modo Play e no jogo publicado. A primeira versão usa um mapa de alturas (heightmap), com uma altura Y por posição XZ. Cavernas e superfícies sobrepostas exigirão meshes complementares e, futuramente, máscaras de abertura.

## Entregas

| Versão | Fases | Resultado esperado |
|---|---|---|
| Terrain 1.0 | 0–4 | Criar um terreno, esculpir, desfazer, pintar quatro materiais, salvar, reabrir e caminhar sobre ele |
| Terrain 2.0 | 5–8 | Gerar mapas, distribuir vegetação e prefabs, otimizar a renderização e construir estradas e corpos d’água |
| Terrain 3.0 | 9 | Carregar regiões de um mundo aberto sob demanda e gerar biomas |

## Arquitetura

Uma entidade ECS representa o terreno na cena. O sistema gerencia internamente as divisões espaciais (chunks), mantendo a hierarquia do editor livre de entidades técnicas. Os dados de altura na CPU são a fonte comum para edição, renderização, raycast e física.

```mermaid
flowchart TD
    Editor[EditorLayer e Inspector] --> Controller[TerrainController]
    Controller --> System[TerrainSystem]
    Component[TerrainComponent] --> System
    System --> Data[TerrainData]
    Data --> Chunks[TerrainChunk]
    Data <--> Storage[TerrainSerializer]
    Storage <--> Assets[Assets do projeto]
    Chunks --> Render[TerrainRenderer]
    Chunks --> Physics[TerrainPhysics]
    Chunks --> Vegetation[Foliage]
    Render --> Freya[Freya / Vulkan]
    Physics --> Jolt[Jolt Physics]
    Vegetation --> Freya
```

| Tipo proposto | Responsabilidade |
|---|---|
| `TerrainComponent` | Referenciar o terreno e configurar sombras, colisão e LOD |
| `TerrainSettings`, `TerrainData`, `TerrainLayer` | Guardar dimensões, alturas, materiais e pesos de pintura |
| `TerrainChunk` | Manter coordenadas, limites espaciais, handles de mesh e colisor, LOD e estado de atualização |
| `TerrainController` | Registrar intenções de edição |
| `TerrainSystem` | Processar alterações e coordenar as atualizações dos recursos derivados |
| `TerrainBrush`, `TerrainRaycast` | Aplicar operações locais e localizar o ponto sob o cursor |
| `TerrainMeshBuilder` | Gerar vértices, índices, normais e tangentes |
| `TerrainRenderer` | Submeter chunks visíveis ao Freya com os materiais e o LOD escolhidos |
| `TerrainPhysics` | Integrar colisores estáticos pelo backend de física existente |
| `TerrainSerializer` | Ler, validar, versionar e gravar o asset |
| `TerrainHistory` | Registrar operações reversíveis no editor |
| `TerrainGenerator` | Produzir relevo procedural reproduzível por seed |

Registrar componentes e serviços em `FriggaExtension`. Garantir que a edição funcione com a simulação parada, pois apenas a pipeline Render continua ativa. Manter o acesso ao backend físico sob responsabilidade do sistema de física. Usar `skr::Arc` para propriedade compartilhada e `skr::WeakArc` para referências de retorno sem propriedade.

### Organização proposta

```text
include/Frigga/
  ECS/Components/TerrainComponent.hpp
  ECS/Systems/TerrainSystem.hpp
  Terrain/                     Dados, configurações, operações e interfaces públicas
src/Frigga/
  ECS/Systems/TerrainSystem.cpp
  Terrain/                     Implementações, geração de meshes e serialização
  Render/TerrainRenderer.cpp
src/Editor/
  Panels/EditorLayer.cpp       Entrada do viewport e seleção
  Panels/Terrain/              TerrainPanel, Sculpt, Paint, Foliage e Generator
  Tools/Terrain/               TerrainEditorTool, TerrainBrushPreview e TerrainHistory
test/
  Engine/Terrain/
  Editor/
```

## Dados e divisão espacial

Configuração inicial proposta para um terreno quadrado. A resolução conta amostras e o tamanho do chunk conta quadriláteros por lado.

```cpp
struct TerrainSettings
{
    std::uint32_t resolution = 1025;
    std::uint32_t chunkSize = 64;
    float width = 1024.0f;
    float depth = 1024.0f;
    float minHeight = -100.0f;
    float maxHeight = 500.0f;
};

struct TerrainComponent
{
    std::uint32_t terrainId = 0;
    bool castShadows = true;
    bool enableCollision = true;
    bool enableLOD = true;
};

struct TerrainData
{
    TerrainSettings settings;
    std::vector<float> heights;
    std::vector<TerrainLayer> layers;
    std::vector<std::uint8_t> splatmaps;
};
```

O identificador de runtime será resolvido a partir de uma referência estável ao asset. A opção de LOD só deve aparecer no editor quando houver suporte implementado.

| Resolução | Lado com espaçamento de 1 m | Chunks de 64 × 64 | Memória aproximada das alturas em float |
|---|---:|---:|---:|
| 257 × 257 | 256 m | 16 | 258 KiB |
| 513 × 513 | 512 m | 64 | 1 MiB |
| **1025 × 1025** | **1.024 m** | **256** | **4 MiB** |
| 2049 × 2049 | 2.048 m | 1.024 | 16 MiB |
| 4097 × 4097 | 4.096 m | 4.096 | 64 MiB |
| 8193 × 8193 | 8.192 m | 16.384 | 256 MiB |

Medir separadamente meshes, texturas, colisores, histórico e vegetação. Validar que a resolução menos um seja divisível pelo tamanho do chunk no MVP. Cada chunk de 64 × 64 usa 65 × 65 amostras. Chunks adjacentes consultam as mesmas amostras nas bordas.

### Atualização durante a escultura

1. Intersectar o raio do cursor com as caixas delimitadoras dos chunks e depois com a superfície triangulada.
2. Identificar as amostras cobertas pelo pincel e guardar os valores originais na primeira alteração de cada amostra.
3. Aplicar a operação ao heightmap, respeitando limites de altura e interpolando o percurso do mouse.
4. Marcar os chunks afetados, incluindo vizinhos que dependem das bordas para calcular normais.
5. Atualizar limites, normais e buffers das regiões modificadas. Evitar reconstruir o terreno inteiro.
6. Ao terminar o traço, registrar um único comando de histórico e solicitar a atualização dos colisores afetados.

## Editor de mapas

Ativar as ferramentas no viewport ao selecionar uma entidade com `TerrainComponent`. Exibir os controles no Inspector e restaurar os gizmos normais ao trocar de seleção.

```text
Gameplay | Terrain | Animation | Shading | Audio | ECS
Select | Sculpt | Paint | Foliage | Objects | Roads | Water | Generate
┌─────────────────┬─────────────────────────────────┬───────────────────┐
│ Ferramentas     │                                 │ Inspector         │
│ Elevar / baixar │                                 │ Terreno ativo     │
│ Suavizar        │          Scene Viewport         │ Dimensões         │
│ Nivelar         │                                 │ Chunks visíveis   │
│ Definir altura  │        Preview do pincel        │ LOD e draw calls  │
│ Raio e força    │                                 │ Colisão e sombras │
└─────────────────┴─────────────────────────────────┴───────────────────┘
Content Browser | Terrain Layers | Prefabs | History | Console
```

### Criação e interação

- Oferecer criação, importação de heightmap e geração procedural em **Entity → 3D → Terrain**, à medida que forem implementadas.
- Pedir nome, largura, profundidade, resolução, limites de altura, altura inicial, tamanho do chunk e opções de colisão, sombras e LOD. Iniciar em 0 m.
- Integrar a ferramenta em `src/Editor/Panels/EditorLayer.cpp`. Preservar a navegação da câmera e impedir que um traço também selecione uma entidade ou mova um gizmo.
- Usar raycast sobre os dados atuais da CPU mesmo com a física parada. Projetar na superfície dois contornos para o raio e a região de intensidade máxima.
- Usar `EditorUiScale::S` e `EditorUiScale::V` no layout e `ViewportDpi` para coordenadas em pixels. Validar mudanças entre monitores 4K a 200% e FHD a 100%.

### Pincéis e atalhos

O MVP inclui elevar, rebaixar, suavizar, nivelar pela altura capturada e definir altura exata. Evoluir para ruído, rampas entre pontos, carimbos de heightmap, terraços, erosão e aberturas.

Configurar raio, intensidade, queda de intensidade nas bordas, opacidade, espaçamento, rotação, máscaras, altitude e inclinação. Tornar o resultado independente da taxa de quadros.

| Atalho sugerido | Ação |
|---|---|
| Clique esquerdo | Aplicar o pincel |
| Shift + clique | Inverter a operação |
| Ctrl + clique | Selecionar um objeto sob o pincel |
| `[` e `]` | Ajustar o raio |
| Shift + `[` e `]` | Ajustar a intensidade |
| Ctrl + Z / Ctrl + Y | Desfazer / refazer |
| Esc | Cancelar o traço e restaurar os valores anteriores |

### Histórico

Os itens Undo e Redo em `MainLayer.cpp` estão pendentes. Criar uma interface reutilizável `IEditorCommand` com `Execute`, `Undo` e `Redo`. Implementar comandos de escultura, pintura, nivelamento, geração e distribuição de vegetação conforme cada ferramenta entrar no editor.

Guardar o identificador do terreno, a região e os valores anteriores e posteriores das amostras alteradas. Agrupar cada traço em um comando. Desfazer e refazer devem invalidar as mesmas regiões de renderização e colisão que a edição original. Começar com orçamento configurável de 256 MiB.

## Renderização e materiais

O caminho atual de `SceneRenderer::drawMeshes()` usa `WorldTransformComponent`, `MeshComponent` e `MaterialComponent`. Propor `SceneRenderer::drawTerrains()` para submeter os chunks e controlar materiais e LOD. Validar primeiro as APIs da versão do Freya fixada pelo projeto.

Começar com meshes geradas na CPU, material PBR simples, iluminação, sombras, descarte de chunks fora do campo de visão e uploads locais. Avaliar depois deslocamento de vértices por heightmap na GPU, índices compartilhados, arrays de texturas, compute shaders para normais, descarte na GPU e desenho indireto.

### Pintura por camadas

Cada canal RGBA de uma splatmap armazena o peso de uma camada. Normalizar os pesos após a pintura e definir uma camada padrão para amostras sem peso.

| Textura | R | G | B | A |
|---|---|---|---|---|
| Splatmap 0, MVP | Grama | Terra | Rocha | Areia |
| Splatmap 1, expansão | Neve | Lama | Cascalho | Musgo |

Cada camada poderá ter albedo, normal, rugosidade, metalicidade, oclusão ambiente, altura para mistura, escala UV, rotação e tonalidade. Permitir pintar, preencher e limpar com filtros de altitude e inclinação. Avaliar projeção triplanar para encostas íngremes.

Como ponto de partida para regras automáticas, aplicar areia abaixo de 2 m, grama em inclinações inferiores a 30°, rocha acima de 45°, neve acima de 250 m e lama perto da água. Definir prioridades e transições configuráveis quando houver sobreposição.

### Níveis de detalhe

| LOD | Grade | Triângulos por chunk | Distância inicial |
|---|---:|---:|---:|
| 0 | 64 × 64 | 8.192 | 0–100 m |
| 1 | 32 × 32 | 2.048 | 100–250 m |
| 2 | 16 × 16 | 512 | 250–500 m |
| 3 | 8 × 8 | 128 | 500–1.000 m |
| 4 | 4 × 4 | 32 | Acima de 1.000 m |

Ajustar distâncias por benchmarks. Começar com extensões verticais nas bordas (skirts) para ocultar frestas e avaliar conexão de bordas e transição gradual da geometria.

## Física

O backend em `JoltPhysicsWorld.cpp` possui caminhos para Box, Sphere, Capsule e Mesh. Prototipar `JPH::HeightFieldShape` e validar a compatibilidade entre sua amostragem e as 65 × 65 amostras por chunk visual. Permitir regiões físicas de tamanho diferente se necessário.

Manter a resolução de colisão independente do LOD visual. Sincronizar as alterações pendentes antes de entrar em Play. Validar corpos rígidos, personagens, raycasts, inclinação, travessia entre regiões e visualização de colisores pelo debug draw.

## Persistência e publicação

Propor um asset `.fgterrain` com metadados em JSON e arquivos binários para dados volumosos. Ajustar os nomes às convenções do sistema de assets durante a validação.

```text
Assets/Terrains/World01/
  World01.fgterrain
  heightmap.bin
  splatmap0.bin
  splatmap1.bin       (quando houver mais de quatro camadas)
  foliage.bin         (a partir da fase 6)
```

Exemplo de metadados do terreno

```json
{
    "version": 1,
    "name": "World01",
    "resolution": 1025,
    "width": 1024,
    "depth": 1024,
    "minHeight": -100,
    "maxHeight": 500,
    "chunkSize": 64,
    "heightmap": "heightmap.bin",
    "splatmaps": ["splatmap0.bin"],
    "layers": [
        { "name": "Grass", "material": "Materials/Grass", "tiling": 4.0 }
    ]
}
```

Exemplo de referência na cena

```json
{
    "terrain": {
        "asset": "Terrains/World01/World01.fgterrain",
        "castShadows": true,
        "enableCollision": true,
        "enableLOD": true
    }
}
```

- Definir representação binária, ordem dos bytes, contagem de amostras e validação de tamanhos antes de alocar memória.
- Implementar leitura e escrita explícitas em arquivos `.cpp` separados com as APIs de simdjson do projeto.
- Versionar em `FormatVersions.hpp`, preservar cenas existentes e integrar as mudanças de formato a **File → Migrate Project Files**.
- Gravar uma nova geração de arquivos antes de substituir o manifesto. Testar recuperação após falha de gravação.
- Distinguir referências compartilhadas de cópias independentes ao duplicar terrenos.
- Incluir todas as dependências em **Publish Game** e testar a execução fora do editor.
- Exportar APIs públicas com `FRI_API`. Se houver quebra de ABI, atualizar as três versões em `CMakeLists.txt`, `cmake/FriggaSdk.cmake` e `FormatVersions.hpp`.

## Ferramentas de construção de mapas

### Geração procedural

Oferecer prévia, geração por seed e importação e exportação de PNG e RAW de 16 bits. Configurar frequência, amplitude, oitavas, persistência e lacunaridade. Começar com ruído e movimento browniano fracionário (fBm). Avaliar Perlin, Simplex, ridged noise, domain warping, Voronoi e erosão térmica e hidráulica.

Presets planejados incluem planície, colinas, montanhas, ilha, deserto, cânion, arquipélago e vales. Permitir combinar queda de altitude nas bordas, pintura automática e geração de vegetação.

### Vegetação e objetos

Criar uma paleta com pesos por espécie ou prefab, densidade, distância mínima, intervalos de escala, rotação aleatória, alinhamento à normal, prevenção de sobreposição e encaixe no solo. Permitir pintar, apagar e regenerar.

| Conteúdo | Representação |
|---|---|
| Grama, flores, arbustos e pedras decorativas | Instâncias na GPU |
| Árvores decorativas | Instâncias com LOD |
| Árvores interativas e construções | Prefabs com entidades ECS |
| Objetos de gameplay | Entidades ECS |

Para posicionar construções e objetos, incluir encaixe na grade e no solo, distribuição em linha ou área, detecção de sobreposição e nivelamento sob a construção.

### Estradas e água

Usar splines para estradas, trilhas, rios e cercas. Permitir ajustar alturas, suavizar margens, pintar materiais, remover vegetação, gerar meshes e colisão e distribuir postes ou cercas.

Implementar água progressivamente, começando por um plano de altura configurável. Evoluir para lagos poligonais, rios por splines, reflexão, refração, espuma nas margens e volumes de interação física.

## Plano de execução

Estimativas em dias úteis para um desenvolvedor dedicado. Os prazos dependem da validação do Freya e do Jolt. Reestimar após a fase 0.

| Fase | Esforço | Acumulado | Critério de conclusão |
|---|---:|---:|---|
| 0. Validação técnica | 2–4 | 2–4 | Um chunk deformável renderizado com colisão |
| 1. Fundação | 5–8 | 7–12 | Criar, salvar, reabrir e visualizar um terreno |
| 2. Escultura | 7–10 | 14–22 | Editar em tempo real com histórico |
| 3. Física | 3–5 | 17–27 | Caminhar e interagir com o relevo editado |
| 4. Materiais | 7–12 | 24–39 | Pintar quatro camadas e publicar o MVP |
| 5. Geração | 4–7 | 28–46 | Reproduzir mapas por seed e importar alturas |
| 6. Vegetação e objetos | 8–12 | 36–58 | Distribuir e persistir instâncias e prefabs |
| 7. Otimização | 7–12 | 43–70 | Validar LOD, transições e desempenho |
| 8. Mapas avançados | 12–20 | 55–90 | Integrar estradas, água e ferramentas de construção |
| 9. Mundo aberto | A estimar | A estimar | Carregar regiões de forma independente |

### Fase 0 — Validação técnica

- [ ] Verificar criação, atualização e liberação de meshes no Freya, shaders personalizados e arrays de texturas.
- [ ] Prototipar um chunk deformável com colisão Jolt e medir o custo de reconstrução.
- [ ] Confirmar integração com assets, publicação, versionamento e ABI do SDK.

### Fase 1 — Fundação

- [ ] Criar componente, configurações, dados, chunks e geração de meshes.
- [ ] Registrar serviços e integrar renderização, criação pelo editor e câmera.
- [ ] Implementar serialização, migração e testes de persistência.

### Fase 2 — Escultura

- [x] Integrar seleção, raycast, prévia e captura de entrada ao viewport da cena.
- [ ] Implementar pincéis básicos, configurações e atualização parcial.
- [ ] Integrar cancelamento, Undo e Redo.

### Fase 3 — Física

- [ ] Integrar colisores regionais ao Jolt e atualizar as regiões alteradas.
- [ ] Sincronizar o modo Play e validar personagens, corpos rígidos e debug draw.

### Fase 4 — Materiais

- [ ] Criar camadas, splatmaps e shaders PBR.
- [ ] Implementar pintura manual e automática com filtros de altitude e inclinação.
- [ ] Persistir materiais e validar o MVP em um jogo publicado.

### Fase 5 — Geração

- [ ] Implementar seed, ruído, presets e prévia.
- [ ] Importar e exportar heightmaps de 16 bits.

### Fase 6 — Vegetação e objetos

- [ ] Criar paleta e ferramentas de pintura, apagamento e distribuição de prefabs.
- [ ] Integrar instancing, filtros, espaçamento e persistência.

### Fase 7 — Otimização

- [ ] Implementar LOD e resolver transições entre chunks.
- [ ] Avaliar geração assíncrona, reduzir uploads e medir memória.
- [ ] Exibir estatísticas e criar benchmarks reproduzíveis.

### Fase 8 — Mapas avançados

- [ ] Implementar splines, estradas, caminhos, lagos e rios.
- [ ] Integrar ferramentas de construção e distribuição procedural de objetos.

### Fase 9 — Mundo aberto

- [ ] Planejar particionamento do mundo, streaming assíncrono e carregamento regional de entidades.
- [ ] Validar terrenos adjacentes e origem flutuante.
- [ ] Evoluir para biomas, erosão avançada e geração em runtime.

## Testes e critérios de aceitação

Criar arquivos `*Spec.cpp` em `test/Engine/Terrain/` para TerrainData, TerrainChunk, TerrainMeshBuilder, TerrainBrush, TerrainRaycast, TerrainSerializer, TerrainPhysics, TerrainGenerator e TerrainLOD. Cobrir TerrainHistory e TerrainEditorTool em `test/Editor/`.

- [ ] Editar o encontro de quatro chunks sem frestas, descontinuidades de normais ou divergência de colisão.
- [ ] Reproduzir o mesmo traço em diferentes taxas de quadros e comparar alturas dentro da tolerância definida.
- [ ] Cancelar, desfazer e refazer operações restaurando alturas e pesos.
- [ ] Salvar e reabrir sem perda de dados, rejeitar arquivos truncados e carregar cenas antigas.
- [ ] Validar o modo Play, a publicação e a liberação de recursos ao fechar a cena.
- [ ] Verificar escala da interface, precisão do cursor e navegação entre monitores.

Antes de executar os testes, verificar se há outro processo Ninja ou CMake usando o diretório compartilhado. Compilar todos os alvos com `cmake --build build` e executar `ctest --test-dir build --output-on-failure`, seguindo o `AGENTS.md` do projeto.

### Metas de desempenho a validar

| Métrica | Meta inicial |
|---|---:|
| Terreno de referência | 1025 × 1025 |
| Taxa durante edição | ≥ 60 FPS |
| Atualização do pincel na CPU | < 4 ms |
| Resposta visual | Até 1 quadro |
| Reconstruções integrais durante escultura local | 0 |
| Orçamento configurável do histórico | 256 MiB |

Registrar hardware, resolução do viewport, configuração da build, raio do pincel e quantidade de chunks visíveis em cada medição. As metas são propostas para validação, sem medições disponíveis nesta etapa.

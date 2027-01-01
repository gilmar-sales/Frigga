# Terreno

Terreno de mapa de alturas editável no Editor, igual em Edit, Play e no jogo publicado.
A base é a API de terreno da Freya (`v0.92.0`, ver `docs/terrain.md` da Freya).

## Pesquisa

| Sistema | O que vale adotar |
|---|---|
| [Unity Terrain](https://docs.unity3d.com/Manual/terrain-UsingTerrains.html) | Pincéis (elevar, suavizar, altura fixa, stamp, buracos), camadas pintadas, árvores e detalhes |
| [Unreal Landscape](https://dev.epicgames.com/documentation/en-us/unreal-engine/landscape-edit-layers-in-unreal-engine) | Rampa, flatten, erosão, camadas de peso; edit layers não destrutivas |
| [Terrain3D (Godot)](https://80.lv/articles/terrain3d-a-free-terrain-system-for-godot-engine) | LOD por distância, muitas texturas, buracos, instâncias com LOD |
| [CDLOD](https://studylib.net/doc/18275382/continuous-distance-dependent-level-of-detail-for-rendering) | LOD contínuo por distância |

Recursos prioritários: escultura com pincel, pintura de materiais, buracos, vegetação,
geração procedural, erosão, undo, importação/exportação, LOD, colisão e navegação.

A Frigga usa chunks com LOD e saias em vez de clipmap ou CDLOD: os chunks são malhas comuns,
e assim aproveitam o culling por GPU, as sombras virtuais e o picking que a Freya já tem.

## Uso no Editor

1. **Entity → Create Terrain**, ou **Add Component → Terrain**.
2. No Inspector, escolha uma ferramenta. **Brush in viewport** liga e desliga o pincel.
3. Arraste sobre o terreno.

| Aba | Conteúdo |
|---|---|
| Sculpt | Raise, Smooth, Flatten, Set height, Ramp, Stamp, Noise, Terrace, Erosion, Thermal, Holes |
| Paint | Até 8 camadas (texturas albedo/normal/ORM, triplanar, height blend) e auto paint |
| Foliage | Tipos de prefab ou de grama (textura), espalhar e apagar |
| Curves | Prefabs ao longo de curvas: cercas, muros, sebes, pontes |
| Generate | Ruído fractal, ilha, terraços, erosão do terreno todo |
| Settings | Resolução, tamanho, faixa de altura, sombras, colisão, RAW16 |

Atalhos: `Shift` inverte, `[` e `]` mudam o raio (`Shift` muda a força), `Ctrl+Z`/`Ctrl+Y`
desfazem e refazem, `Esc` cancela o traço, `Ctrl+clique` seleciona outro objeto. Os atalhos
valem com o ponteiro sobre o viewport. O histórico dura enquanto a entidade está selecionada.

## Foliage

- **Add prefab**: espalha um prefab. Um prefab só com malhas é desenhado por instancing,
  sem criar entidades. Com qualquer outro componente (colisor, script, luz, áudio, partículas,
  animador...), cada posição vira uma entidade filha do terreno ao dar **Play** e some no
  **Stop**. No modo Edit só as malhas aparecem. Para milhares de instâncias, use prefabs só
  visuais.
- **Add grass**: basta uma textura com transparência. Cada tufo é um conjunto de planos em
  ângulos irregulares. Largura, altura, **Planes** (1 a 4), **Offset** (distância dos planos ao
  centro), **Lean** (inclinação do topo para o centro), **Size variation**, **Base shade**. **Blend base into ground** troca o sombreado por uma transição até a
  **Ground colour** (começa com o tint da primeira camada; em camadas com textura, escolha à
  mão), na altura de **Blend height**. Não há transparência, só cor, tint e
  corte de alfa são ajustáveis por tipo. Se a textura for um atlas, informe **Atlas columns,
  rows** (2 e 2 para um 2x2): com **Tile** aleatório cada plano do tufo usa um quadro, ou fixe um
  (contados por linha, a partir do canto superior esquerdo). **Flip horizontally** e
  **Flip vertically** espelham a imagem. A grama balança com o vento do projeto e só projeta
  sombra em Ultra (a sombra não se move com o vento).
- Cenas antigas com primitiva ou modelo continuam sendo desenhadas.

### Qualidade da grama

**Project Settings → Quality → Foliage**, salvo em `graphics.json` (`foliageQuality`), com o
vento (`windStrength`, `windDirection`, `windSpeed`, `windGustStrength`, `windTurbulence`).
`n` é o **Planes** do tipo.

| | Low | Medium | High (padrão) | Ultra |
|---|---|---|---|---|
| Planos por tufo | max(2, n − 1) | n | n + 2 | n + 4 (máx. 8) |
| Variantes de malha | 2 | 4 | 6 | 8 |
| Tufos por ponto pintado | 0,5 | 1 | 2 | 3 |
| Sombra | não | não | não | sim |

`Off` não desenha a grama; prefabs continuam. Os tufos extras são derivados na renderização e não
são salvos, então a cena é a mesma em qualquer nível. A API é `FoliagePresetFor`,
`TerrainGrassTufts`, `BuildGrassMesh` e `SceneRenderer::SetFoliageSettings`.

## Curves

No viewport, clique para criar pontos (sobre a linha, insere no meio), arraste para mover e
use `Shift`+clique ou `Delete` para remover. `Ctrl+Z` desfaz as edições de pontos.

| Parâmetro | Efeito |
|---|---|
| Pieces / Repeat | Sequência de prefabs; cada um repete N vezes antes do próximo |
| Random order | Sorteia as peças, com peso igual a Repeat |
| Mode: End to end | Peças encostadas, para cercas e muros. Gap, Post em cada junta, Start/End cap |
| Mode: Fixed spacing | Pivôs a cada N metros, para arbustos. Jitter de posição e rotação |
| Stretch to fill / Space evenly | Ajusta para terminar exatamente no fim de cada trecho |
| Height: On the ground / Suspended | Segue o chão, ou fica suspensa entre o chão do primeiro e do último ponto |
| Sag | Suspensa: quanto o meio desce; negativo forma um arco |
| Smooth / Closed | Curva pelos pontos (senão trechos retos) / fecha o contorno |
| Rows, Side offset | Fileiras paralelas e deslocamento lateral |
| Margins, Sink, Scale, Seed | Folgas nas pontas, afundar, variação de escala, semente |

### Pontes

Clique em uma margem e na outra e escolha **Height: Suspended**. As peças ignoram o chão entre
as pontas, inclusive buracos; os pontos intermediários só mudam o traçado visto de cima. Use
**End to end** com um prefab de tábua em Pieces e, para corrimãos, outra curva igual com
**Rows** 2 e **Row spacing** igual à largura da ponte. **Sink** negativo levanta a ponte.
Para andar sobre ela, o prefab precisa de colisor (só existe em Play).

Uma peça corre ao longo do eixo **X** local. Para modelos feitos ao longo de Z, use
**Piece rotation** = 90. No modo End to end o comprimento vem dos limites das malhas, e o
pivô do modelo pode estar no meio ou na ponta.

## API

- `TerrainComponent::splines`, `LayoutTerrainSpline`, `SampleTerrainSpline`.

- `fg::TerrainComponent`: `fra::TerrainData data`, `layers`, `foliageTypes`, `foliage`,
  `castShadows`, `collision`. Depois de alterar vegetação ou curvas, incremente
  `foliageRevision`.
- `Frigga/Terrain/Terrain.hpp`: `ScatterTerrainFoliage`, `EraseTerrainFoliage`,
  `RemoveTerrainFoliageType`, `TerrainFoliageMatrix`, `TerrainCollisionHeights`.
- `IPhysicsWorld::CreateHeightField`: colisor estático criado ao entrar em Play.

```cpp
registry.TryGetComponents<fg::TerrainComponent>(entity, [](fg::TerrainComponent &terrain) {
    terrain.data.Raise({.center = {0, 0}, .radius = 10}, 4.0f);
});
```

A renderização acompanha `data` sozinha. Colisão e NavMesh usam o terreno no momento em que
são construídos: uma edição durante o Play não os atualiza.

## NavMesh

Ao dar Play, o NavMesh é assado em segundo plano e o botão **Play** vira uma barra de
progresso. O jogo já está rodando; os agentes começam a se mover quando o bake termina, e
**Stop** o cancela. O resultado fica em `<cena>.navmesh`, ao lado da cena, e é reaproveitado
enquanto a geometria e as configurações forem as mesmas. É um arquivo gerado e pode ser
apagado. O terreno entra no bake com amostragem compatível com o tamanho das células.

Na janela separada de Play e no jogo publicado o bake é síncrono.

A publicação tem um passo **bake**: o jogo empacotado roda com `--bake-navmesh`, que monta a
física de cada cena com `NavMeshSurface`, sem rodar o gameplay. Um `.navmesh` ainda válido é
mantido; só é refeito quando falta ou não corresponde mais à cena. O passo precisa de janela
e GPU. Se falhar (por exemplo, em CI sem GPU), a publicação continua e o jogo assa ao
carregar. Corpos estáticos criados pelos módulos em runtime não entram nesse bake.

## Formato

Cenas e prefabs usam a versão 24, com o campo `terrain`; a 24 acrescenta a forma dos tufos de
grama (arquivos antigos recebem os valores padrão), a 17 acrescentou curvas suspensas, a 16 acrescenta prefabs, grama e
curvas, e o antigo `mesh` de cada tipo de vegetação é lido como `asset`. O antigo `terrainHeights` (65 × 65)
é migrado ao carregar. Recompile os módulos de gameplay com a ABI 34.

## Sidecar do terreno

Ao salvar uma cena (`SceneSerializer::Save`), os dados pesados do terreno (alturas, pesos,
buracos e instâncias de vegetação) vão para um arquivo ao lado do JSON, `<cena>.<hash>.fgterrain`,
com 16 dígitos hexadecimais minúsculos (FNV-1a do conteúdo codificado). O JSON guarda só o nome
em `"file"`, sem `data` nem `foliage`. O mesmo conteúdo sempre tem o mesmo nome: salvar de novo
sem mudanças não altera o arquivo. Editar o terreno cria um nome novo e apaga o antigo, desde que
nenhum JSON da pasta ainda o cite.

- **Versione o JSON e o `.fgterrain` juntos**, na mesma pasta. Sem o sidecar a cena não abre: o
  carregamento falha e a cena atual fica intacta. O nome precisa ser só um arquivo, sem caminho,
  `..` ou separadores.
- Copiar ou mover uma cena pelo Resources leva junto o sidecar que ela cita. Se outro JSON da
  mesma pasta ainda o cita, o sidecar é copiado, não movido. Um `.fgterrain` não pode ser movido
  nem renomeado pelo Resources, e só pode ser apagado quando nenhuma cena o cita.
- `Serialize` (Play/Stop e MCP `scene_inspect`) continua com o terreno inline, em base64: a string
  em memória não depende de arquivos.
- Cenas antigas com `data` em base64 carregam normalmente; o próximo `Save` as converte.
- Prefabs continuam inline.
- Publish inclui os sidecars: `Scenes/` e `Resources/` são copiados inteiros.

## Limites

- Até 8 terrenos por cena e 8 camadas por terreno.
- Um buraco só remove colisão onde todas as células em volta de uma amostra são buracos;
  um buraco de uma célula continua sólido na física.
- Colisão de vegetação e curvas vem dos corpos rígidos do próprio prefab, e existe só no Play.
- Terrenos dentro de um prefab colocado por outro terreno são ignorados.
- Ainda não há streaming, estradas, água nem edit layers não destrutivas.

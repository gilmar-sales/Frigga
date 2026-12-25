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
| Foliage | Tipos com primitiva ou modelo estático, espalhar e apagar |
| Generate | Ruído fractal, ilha, terraços, erosão do terreno todo |
| Settings | Resolução, tamanho, faixa de altura, sombras, colisão, RAW16 |

Atalhos: `Shift` inverte, `[` e `]` mudam o raio (`Shift` muda a força), `Ctrl+Z`/`Ctrl+Y`
desfazem e refazem, `Esc` cancela o traço, `Ctrl+clique` seleciona outro objeto. Os atalhos
valem com o ponteiro sobre o viewport. O histórico dura enquanto a entidade está selecionada.

## API

- `fg::TerrainComponent`: `fra::TerrainData data`, `layers`, `foliageTypes`, `foliage`,
  `castShadows`, `collision`. Depois de alterar vegetação, incremente `foliageRevision`.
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

Cenas e prefabs usam a versão 14, com o campo `terrain`. O antigo `terrainHeights` (65 × 65)
é migrado ao carregar. Recompile os módulos de gameplay com a ABI 19.

## Limites

- Até 8 terrenos por cena e 8 camadas por terreno.
- Um buraco só remove colisão onde todas as células em volta de uma amostra são buracos;
  um buraco de uma célula continua sólido na física.
- Vegetação não aceita modelos com esqueleto e não tem colisão.
- Ainda não há streaming, splines, estradas, água nem edit layers não destrutivas.

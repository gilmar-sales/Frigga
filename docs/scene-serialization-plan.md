# Plano: serialização de cenas menor e mais rápida

## 1. Como engines AAA fazem

| Ideia | Onde aparece | O que trazemos |
|---|---|---|
| Texto no editor, binário no build | Unity: YAML no editor, binário no player. Unreal: assets com propriedades etiquetadas no editor, "unversioned" no cook | Cena continua JSON; dado volumoso vira binário |
| Não gravar o que é igual ao padrão | Unreal grava o delta contra o arquétipo (CDO); Unity grava só os overrides do prefab | Omitir `null` |
| Tabela compartilhada + índice | Unreal: tabela de nomes e de imports por pacote | **Flyweight** em `shared` |
| Dados pesados fora do documento | Unreal: bulk data; Unity: TerrainData é um asset separado | Sidecar `.fgterrain` |
| Dividir o mundo | Unreal: One File Per Actor / World Partition; no cook os atores voltam para o level | Fora do escopo (308 entidades não justificam) |
| Carregar sem parsear (load-in-place) | Blobs do Unity Entities, caches de level de console | Fora do escopo (ver §6) |
| Filtro antes do compressor | Delta/predição e separação de bytes antes de zstd/Oodle | Preditor planar no heightmap |

Fontes: [Unity, formato texto](https://docs.unity3d.com/Manual/TextSceneFormat.html),
[Unity, overrides de prefab](https://docs.unity3d.com/Manual/yaml-prefab-serialization.html),
[Unreal, One File Per Actor](https://dev.epicgames.com/documentation/unreal-engine/one-file-per-actor-in-unreal-engine),
[Unreal, unversioned properties](https://dev.epicgames.com/documentation/unreal-engine/API/Runtime/Core/FArchive/SetUseUnversionedPropertySeriali-),
[filtros antes da compressão](https://aras-p.info/blog/2023/02/01/Float-Compression-3-Filters/).

## 2. Diagnóstico (medido em `MyGame/Scenes/Kanto.json`, v17, 308 entidades)

| Parte | Bytes | % de 14,38 MB |
|---|---:|---:|
| `terrain.data` (base64 de 7,7 MB) | 10,3 MB | 72% |
| `terrain.foliage` (26 121 instâncias em texto) | 2,05 MB | 14% |
| Resto do terreno, entidades, indentação | ~2 MB | 14% |

Sem o terreno, as entidades ocupam 583 KB (341 KB minificado, **7 KB com zstd**).

| Experimento nas entidades | Texto formatado | zstd -19 |
|---|---:|---:|
| Hoje | 583 KB | 7,3 KB |
| Sem `null` | 367 KB | 6,8 KB |
| Sem `null` + flyweight | 184 KB | 6,8 KB |

| Experimento no heightmap 2049² | Tamanho |
|---|---:|
| Atual (delta 1D + RLE), em base64 dentro do JSON | 6,3 MB |
| Atual + zstd -19 | 2,45 MB |
| Preditor planar + zigzag + separação de bytes, zstd -3 | 1,38 MB |
| Idem, zstd -19 | 1,25 MB |

Pesos: ~0,95–1,0 MB comprimidos. Foliage: 522 KB binário, ~353 KB com zstd.

**Conclusões**
- O ganho grande está no terreno. Meta: `Kanto` de 14,4 MB para menos de 3 MB no total.
- Flyweight reduz pela metade o **texto** das entidades (diffs, edição, parse), mas quase nada
  depois de compactado, porque o compressor já elimina repetição.
- Em memória o Flyweight já existe: `MaterialComponent` guarda só um `materialId` do
  `AssetRegistry`. O plano aplica o padrão ao arquivo.

## 3. Conceitos

**Flyweight.** Separa o estado *intrínseco* (igual em muitos objetos: os valores de um material)
do *extrínseco* (próprio de cada um: o transform). O intrínseco é guardado uma vez numa fábrica,
e cada objeto guarda uma referência. No arquivo, a fábrica é `shared` e a referência é um índice:

```json
{
  "version": 18,
  "shared": { "materials": [ { "default": false, "albedo": "grass.png" } ] },
  "entities": [ { "name": "A", "materialRef": 0 }, { "name": "B", "materialRef": 0 } ]
}
```

**Preditor planar.** Num terreno liso, `h[x,z] ≈ esquerda + cima - diagonal`. Gravamos só o
erro da previsão, um número próximo de zero. O *zigzag* mapeia -1→1, 1→2, -2→3, e separar o byte
baixo do alto deixa o plano alto quase todo zerado, o que o zstd comprime muito bem.

## 4. Decisões

1. **A string em memória continua autossuficiente.** `SceneSerializer::Serialize` (Play/Stop,
   MCP `scene_inspect`) mantém materiais inline e o terreno em base64. O formato compacto
   (`shared` e sidecar) é aplicado só por `Save`; o leitor aceita as duas formas.
2. **Nome do sidecar por conteúdo:** `<stem>.<hash16>.fgterrain`, na pasta da cena. Grava-se o
   sidecar, depois o JSON (arquivo temporário + rename), e só então se apaga o antigo. Uma queda
   no meio nunca deixa a cena apontando para dados errados.
3. **Nenhuma mudança no Freya:** o codec usa a API pública de `fra::TerrainData`.
4. **Compatibilidade:** cenas v17 ou mais antigas continuam abrindo. A versão nova é 18.
5. **Nova dependência:** zstd v1.5.7 (FetchContent, estática, privada ao `Frigga`).

## 5. Tarefas (uma por vez, cada uma com build e testes)

### T1: arrays de escalares numa linha
`src/Frigga/Serialization/JsonPretty.cpp`. Um array sem objetos nem arrays dentro é escrito em
uma linha: `"position": [1.0, 2.0, 3.0]`. Strings com `[ ] { } ,` não podem confundir o
algoritmo. Arrays de objetos continuam multilinha. Array vazio continua `[]`. JSON inválido
continua voltando intacto. Testes em `test/Engine/Serialization/JsonPrettySpec.cpp`.

### T2: omitir `null`
`ObjectWriter::Member` (`SceneSerializationJson.hpp`) não escreve a chave quando o valor é um
`std::optional` vazio. O leitor já trata chave ausente como `nullopt`. Teste: a cena salva não
contém `": null` no nível da entidade e o ciclo salvar → carregar preserva tudo.

### T3: codec binário do terreno (funções puras, sem ligar na cena)
- zstd em `cmake/FriggaDependencies.cmake`, ligado `PRIVATE` ao módulo e ao `Frigga`.
- `src/Frigga/Scene/Serialization/TerrainSidecar.{hpp,cpp}`, com
  `std::vector<std::byte> EncodeTerrainSidecar(const fra::TerrainData &, std::span<const TerrainFoliageInstance>)`
  e `std::optional<TerrainSidecar> DecodeTerrainSidecar(std::span<const std::byte>)`.
- Layout: `"FGT1"`, `u32` versão = 1, `u64` tamanho descomprimido, frame zstd nível 9. Payload
  little-endian: `TerrainDesc` (2×u32, 4×f32); alturas quantizadas como em `ExportRaw16`,
  resíduo planar em zigzag, plano baixo e depois alto; 8 planos de pesos; holes (um byte por
  célula); `u32` contagem de foliage; `type` (u32), `x`, `z`, `yaw`, `scale` (f32), cada campo
  em um bloco contíguo (SoA).
- Decodificar entrada truncada, corrompida ou com tamanhos absurdos devolve `nullopt`, sem
  crash e sem alocar antes de validar.
- Teste principal: `decodificado.Serialize() == original.Serialize()` e foliage idêntica.

### T4: flyweight em `shared`
`materials`, `rigidBodies` e `userComponents` (a lista inteira da entidade). Malhas ficam de
fora: 234 valores únicos em 308.
- Duas funções sobre `SceneDocument`: `InternShared` (antes de escrever) e `ExpandShared`
  (logo depois de ler). `Build` e `CollectAssets` não mudam.
- Entidade ganha `materialRef`, `rigidBodyRef`, `userComponentsRef`. A forma inline continua
  válida. Índice fora da faixa é erro de parse. `runtimeMaterialId` participa da chave.
- Prefab e clipboard continuam inline.
- **Cuidado:** as migrações de `SceneSerializerMigrations.cpp` procuram texto (`"rigidBody"`).
  Elas não podem alterar um documento v18.
- `FormatVersion::Scene` passa a 18.

### T5: ligar o sidecar em `Save` / `Load`
- `SceneTerrainDto` ganha `std::optional<std::string> file`.
- `Save`: codifica, grava o sidecar, grava o JSON por temporário + rename, remove sidecars que
  nenhum `*.json` da pasta referencia (só arquivos `<stem>.<16 hex>.fgterrain`).
- `Load` e `SceneLoader`: `ParseScene` recebe a pasta da cena e lê o sidecar (pode rodar fora
  da thread principal). `file` deve ser um nome simples, sem separadores nem `..`.
- Conferir quem mais lê, move, copia, renomeia ou apaga cenas: `AssetMove`, `AssetReferences`,
  `PublishPipeline`, `ProjectSession`, `ProjectMigrator`, `ProjectScaffold`, `src/Runtime`.
- Documentar em `docs/terrain.md`.

### Revisão e verificação (modelo principal)
Revisar cada diff, rodar a suíte completa e medir com uma **cópia** de `Kanto.json`.

## 6. Fora do escopo, por enquanto

- **Cena binária "cozida" no publish:** as entidades têm ~200 KB; o ganho seria pequeno.
- **Terreno em tiles com streaming:** faz sentido se o mapa passar de 2049² ou o load pesar.
- **One File Per Actor:** útil com várias pessoas editando a mesma cena.
- **Quantizar foliage** (x/z em 16 bits): perde precisão para ganhar ~150 KB.
- **Git:** o `.fgterrain` é binário e cada edição do terreno cria um arquivo novo no histórico.
  Se o repositório crescer, usar Git LFS para `*.fgterrain`.

## 7. Resultado (27/12/2026)

T1 a T5 implementadas. Ida e volta medida em uma cópia do projeto, build Debug:

| Cena | Antes | Depois: `.json` + `.fgterrain` | Save | Load antes → depois |
|---|---:|---:|---:|---:|
| Kanto | 14,38 MB | 0,14 MB + 2,89 MB | 2,8 s | 1,4 s → 0,9 s |
| main | 1,08 MB | 0,21 MB + 0,01 MB | 0,15 s | 0,26 s → 0,08 s |
| menu | 24 KB | 13 KB | 0,03 s | 0,05 s → 0,002 s |

As alturas, os pesos e o foliage do Kanto saíram idênticos byte a byte. A medição rodou sem GPU,
então parte das malhas dos GLB não foi carregada: o `.json` real deve ficar um pouco maior que o
da tabela.

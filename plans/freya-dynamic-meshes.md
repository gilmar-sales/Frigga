# Meshes dinâmicas e compute público no Freya

O primeiro consumidor será o terreno editável do Frigga. A entrega inicial deve permitir esculpir um chunk de 65 × 65 vértices durante uma sessão inteira com o mesmo handle, sem recriar a mesh e sem aumentar continuamente a memória ocupada. A API de compute será uma entrega independente, usando geração de normais como primeiro caso de integração.

## Base verificada na v0.74.3

- Trabalhar no repositório irmão Freya. O Frigga fixa a versão em `cmake/FriggaDependencies.cmake`. Usar o checkout local para integração e atualizar a tag após publicar a versão do Freya. Evitar alterações em `build/_deps`.
- `src/Freya/Asset/MeshPool.cpp` acrescenta geometria aos buffers compartilhados, chama `SubmitAndWait` na criação e calcula a caixa delimitadora (AABB). `Destroy` recicla o registro e retém a geometria.
- `src/Freya/Core/Frame/Renderer.cpp` espera o frame correspondente e coleta recursos aposentados em `BeginFrame`. Outros frames ainda podem ler a mesma geometria.
- `src/Freya/Core/Gpu/IndirectDrawSystem.cpp` sincroniza metadados por sinalização de alterações ou contagem. Há também um retorno antecipado por versão da cena. Uma deformação pode preservar tanto a contagem quanto a lista de instâncias.
- `include/Freya/Asset/ShaderCompiler.hpp` já expõe `ShaderStage::Compute` e reconhece arquivos `.comp`. Falta uma interface pública para executar o resultado e compartilhar recursos com o desenho.

## 1. Contrato de mesh dinâmica

Adicionar operações a `include/Freya/Asset/MeshPool.hpp`. Assinaturas propostas, sujeitas às convenções do Freya.

```cpp
MeshHandle CreateDynamicMesh(std::span<const Vertex> vertices,
                             std::span<const std::uint32_t> indices);

MeshUpdateResult UpdateVertices(MeshHandle mesh, std::uint32_t firstVertex,
                                std::span<const Vertex> vertices);
```

- Manter o caminho estático existente. Começar com topologia fixa, um LOD, sem skinning e índices imutáveis. Alterar a resolução exige outra alocação.
- Guardar capacidade e cópia CPU dos vértices apenas para meshes dinâmicas. Validar handle e geração, tipo de mesh, limites sem overflow, posições finitas e índices na criação. Retornar erros explícitos sem modificar os dados em caso de falha.
- Receber alterações na thread de renderização e copiar os dados antes do retorno. A última escrita prevalece em intervalos sobrepostos. Chamadas após o fechamento da fila entram no próximo frame.
- Reutilizar faixas de vértices e índices liberadas por meshes dinâmicas somente depois da aposentadoria dos frames usuários. Invalidar uploads pendentes ao destruir o handle. Incluir registros de LOD e memória CPU na análise de reutilização.

## 2. Upload e sincronização

1. Reservar uma área de staging por frame em voo e reutilizá-la após a espera da fence daquele slot. Agrupar intervalos adjacentes e sobrepostos por mesh. Medir quando compensa enviar o chunk inteiro.
2. Registrar cópias na fila gráfica antes do primeiro consumidor da geometria. Ordenar leituras anteriores de vértices antes da escrita de transferência e tornar a escrita visível às leituras seguintes. Incluir outros consumidores efetivos do buffer. Se outra fila acessar a faixa, declarar a dependência entre filas e tratar a propriedade da memória.
3. Usar offsets relativos à mesh para a API e offsets absolutos em bytes para a cópia. Resolver o buffer de destino depois de eventuais expansões. Manter recursos antigos vivos até a conclusão dos comandos.
4. Evitar esperas por mesh, `DeviceWaitIdle` e alocações Vulkan por traço. Medir bytes enviados, regiões copiadas, memória reservada e tempo de CPU e GPU.

## 3. Visibilidade e consistência

- Recalcular a AABB exata pela cópia CPU uma vez por mesh alterada no lote. Testar a redução dos limites quando o antigo pico for rebaixado.
- Propagar uma revisão de geometria e limites aos consumidores antes dos retornos antecipados. Atualizar dados de culling CPU e GPU, inclusive quando as instâncias permanecerem idênticas. Proteger as tabelas de metadados ainda em uso por frames anteriores.
- Garantir que desenho direto, indireto, sombras, profundidade e picking usem a mesma versão. Testar frame descartado, redimensionamento, múltiplos frames em voo e reutilização de handle.

## 4. Integração no Frigga

- Criar um handle por chunk ativo, com material PBR e transformação da entidade. Compensar a origem local do chunk para coincidir com a grade centralizada do editor. Manter handles de runtime fora do JSON.
- Usar `TerrainData::BuildChunk` na criação. Primeiro atualizar todos os vértices de cada chunk afetado. Depois passar intervalos por linha, incluindo a margem para normais nas bordas compartilhadas.
- Invalidar também em Undo, Redo, Reset, importação RAW16 e carregamento. Liberar os recursos no descarregamento, remoção do componente ou destruição da entidade.
- Desenhar a superfície no Editor e em Play. Manter o contorno do pincel e tornar a grade opcional. Preservar o heightmap CPU como referência para serialização, raycast e física.

## 5. API pública de compute

Reutilizar o compilador GLSL e aceitar SPIR-V pré-compilado. O consumidor declara o trabalho e os recursos, enquanto o Freya gerencia pipelines, descritores, comandos, sincronização e descarte.

| Entrega | Escopo | Validação |
|---|---|---|
| C1 | Pipeline por handle, buffers de armazenamento, bindings explícitos de leitura e escrita, push constants, dispatch por grupos e leitura assíncrona | Somar vetores com tamanho não múltiplo do grupo e comparar com CPU |
| C2 | Dependências entre transferência, compute e desenho na fila gráfica. Expor uma visão limitada à faixa da mesh dinâmica e validar layout e permissões | Gerar normais de um heightmap e desenhar no mesmo frame sem leitura de volta |
| C3 | Imagens de armazenamento, transições de layout e amostragem em materiais | Pintar uma máscara e amostrá-la no material do terreno |
| C4 | Dispatch indireto e filas assíncronas conforme medições | Distribuição e culling de vegetação em escala |

Validar limites do dispositivo, compatibilidade dos bindings, dimensões dos grupos e vida útil dos handles. Para buffers de vértices, verificar suporte a uso como storage e diferenças de alinhamento entre o layout C++ e GLSL. Preferir um buffer intermediário se o layout não for compatível. Não expor os buffers globais inteiros.

Definir um único produtor por atributo em cada etapa. Na primeira integração a CPU fornece alturas e limites, e o compute gera normais após os uploads. Se a GPU passar a alterar posições, exigir limites conservadores ou redução de AABB e definir como física e salvamento recebem as mudanças antes de habilitar essa opção.

## Critérios de aceite

- [ ] Testes de intervalos, handles inválidos, escrita sobreposta, destruição com upload pendente e reaproveitamento de memória.
- [ ] Testes de GPU com validação de sincronização e pelo menos dois frames em voo. Exercitar caminhos direto e indireto.
- [ ] Executar 10.000 atualizações após aquecimento e ciclos de criação e remoção. Confirmar estabilização de memória, sem crescimento proporcional às edições e sem espera síncrona por atualização.
- [ ] Elevar um pico para dentro do campo de visão, rebaixá-lo e verificar culling, sombras, picking e bordas em dois chunks vizinhos.
- [ ] Comparar CPU e compute em terreno plano, inclinado e com bordas. Registrar tempos e volume transferido antes de trocar o caminho padrão.
- [ ] Executar os testes do Freya, compilar todos os alvos do Frigga e rodar o CTest antes de atualizar a dependência.

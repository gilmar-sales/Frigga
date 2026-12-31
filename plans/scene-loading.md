# Carregamento de cenas com tela de loading

**Estado**: implementado (etapas 1 a 5). O uso está em `docs/gameplay/scene-loading.md`; o texto abaixo é a proposta original, e a seção "Problema" descreve o motor antes dela.

## Problema

Um módulo de gameplay não tem como pedir a troca de cena.

- `Scene::LoadScene` é síncrono e destrói as entidades na hora. Chamá-lo de um sistema troca o ECS durante o `Registry::Update`, com o frame sendo gravado.
- O mundo físico só é montado em `SceneSimulationState::applyPlay`. Trocar de cena em Play exige `Stop`, `LoadScene`, `Play`, e o `Stop` ainda restaura o snapshot antigo, que é descartado em seguida.
- No Editor, `Stop` e `Play` podem ser adiados (`SetDeferModeChanges`) e há um único comando pendente.
- Não existe fila de "executar entre frames". Os setters do renderer que recriam swapchain ou render targets (VSync, SSAO, bloom) têm o mesmo problema.
- A carga bloqueia a thread principal, então não há como animar um loading.

Contorno usado hoje (`MyGame/Modules/mainmenu/src/FrameBoundary.hpp`): o módulo publica um `SDL_EVENT_MOUSE_MOTION` sintético e roda o trabalho no listener de `fra::MouseMoveEvent`, chamado por `PumpEvents` entre frames. Funciona, mas depende de detalhe interno do Freya.

## API proposta

```cpp
namespace fg
{
    enum class SceneLoadPhase : std::uint8_t { Idle, Preparing, Loading, Activating, Failed };

    struct SceneLoadStatus
    {
        SceneLoadPhase phase = SceneLoadPhase::Idle;
        float progress = 0.0f; // 0..1, monotônico durante um pedido
        std::filesystem::path scene;
        std::string error;
    };

    struct SceneLoadOptions
    {
        float minimumSeconds = 0.0f; // evita o loading "piscar"
        bool waitForActivation = false; // espera Activate(), para "pressione para continuar"
    };

    class SceneLoader // singleton, injetável em sistemas
    {
      public:
        bool Request(std::filesystem::path scene, SceneLoadOptions options = {});
        void Activate();
        [[nodiscard]] const SceneLoadStatus &Status() const;
    };

    class FrameDispatcher // singleton
    {
      public:
        void Post(std::function<void()> task); // roda antes do próximo BeginFrame
    };
}
```

Regras:

- Caminho relativo à raiz do projeto.
- `Request` devolve `false` se já houver um pedido em andamento.
- Falha de leitura ou parse mantém a cena atual e preenche `error`. Hoje `LoadScene` limpa a cena antes e cria entidades padrão quando falha.
- A tela de loading é do jogo: o motor só informa fase e progresso.

## Etapas

Cada etapa é entregue e testada sozinha.

### 1. `FrameDispatcher`

`AbstractApplication::Update` drena a fila no início, ao lado de `ServiceGpuStreaming`. Tarefas postadas durante a drenagem ficam para o frame seguinte. Módulos descarregados precisam ter suas tarefas descartadas, para não chamar código após o `dlclose`.

**Teste:** ordem de execução, repost e descarte no unload.

### 2. Troca síncrona com `SceneLoader`

`Request` marca o pedido. O dispatcher executa: parar áudio, desmontar a física, `LoadScene`, montar a física, continuar em Play. Sem `Stop`/`Play` e sem restaurar snapshot.

No Editor, o `Stop` precisa voltar para a cena e o caminho que estavam abertos ao dar Play, não para a última cena carregada.

**Teste:** troca A para B monta os corpos de B; `Stop` no Editor restaura A; arquivo inválido mantém A.

### 3. Ciclo de vida para os sistemas

Eventos `SceneUnloading` e `SceneLoaded`. Sistemas guardam ids de entidade e outros estados entre frames (spawns, FX, retratos), e precisam zerá-los.

**Teste:** ida e volta entre duas cenas sem ids pendurados.

### 4. Carga em segundo plano

Separar `SceneSerializer::Load` em duas partes:

- **Preparar** (worker): ler o JSON, fazer o parse, decodificar texturas e importar modelos para memória.
- **Ativar** (thread principal, entre frames): criar recursos de GPU e entidades.

O `AssetRegistry` hoje não é seguro para uso concorrente, então o worker não pode escrever nele. Antes desta etapa, verificar o que o Freya já oferece para upload assíncrono (`UploadTicket`, `PreparedModel`).

Enquanto a carga roda, a cena antiga (ou só a UI de loading) continua sendo desenhada. O progresso é o número de assets prontos sobre o total, coletado no parse.

**Teste:** progresso monotônico; frames continuam sendo apresentados durante a carga.

### 5. Migrar o menu do MyGame

Trocar `FrameBoundary` e `startGame` por `SceneLoader` e `FrameDispatcher`, e desenhar a barra com `Status().progress`.

## Pontos em aberto

- Carga aditiva (mapa em pedaços) fica fora deste plano, mas `Request` não deve impedir um modo `Additive` no futuro.
- ~~Orçamento de upload por frame na ativação~~: resolvido fazendo o upload e o cálculo dos cascos dos colisores fora da thread principal.

# Eventos de início e fim do Play

**Estado**: implementada (ver `docs/gameplay/play-mode-events.md`).

Resultado da etapa 1: o Freyr cria os sistemas no primeiro `Update` do pipeline e só então eles
assinam, portanto um `Flush` antes do `Play()` não adiantaria; ficou apenas a regra de ler
`IsPlaying()`. Fechar o Editor em Play ou o jogo publicado não passa por `applyStop`.

## Problema

Um sistema de gameplay não é avisado quando o Play começa ou termina. `fr::System` só tem
`PreUpdate`, `Update` e `PostUpdate`, então quem precisa reagir à transição consulta
`SceneSimulationState::IsPlaying()` a cada quadro e guarda o valor anterior.

`SceneUnloading` e `SceneLoaded` não substituem isso:

- o Play não envia nenhum dos dois, porque as entidades continuam as mesmas;
- o Stop envia os dois, mas eles também são enviados ao abrir ou trocar de cena.

## Proposta

Dois eventos em `include/Frigga/Scene/SimulationEvents.hpp`, no mesmo formato de `SceneEvents.hpp`:

```cpp
namespace FRIGGA_NAMESPACE
{
    /// Enviado depois que a sessão de Play começou: física montada e IsPlaying() verdadeiro.
    struct FRI_API PlayStarted: fr::Event
    {
        std::uint64_t session = 0; // SceneSimulationState::PlaySession()
    };

    /// Enviado depois que o Stop restaurou a cena de Edição e IsPlaying() é falso.
    struct FRI_API PlayStopped: fr::Event
    {
        std::uint64_t session = 0;
    };
}
```

Uso em um sistema:

```cpp
mStopped = registry->AddEventListener<fg::PlayStopped>(
    [this](const fg::PlayStopped &) { release(); });
```

O sistema guarda o `skr::Arc<fr::ListenerHandle>`; a assinatura vive enquanto ele existir.

## Semântica

| Situação | Evento |
|---|---|
| Edição → Play | `PlayStarted`, no fim de `applyPlay` |
| Play → Stop | `SceneUnloading`, `SceneLoaded` (já existem) e depois `PlayStopped`, no fim de `applyStop` |
| Pause, Resume, Step, pausa do jogo | nenhum |
| `Play()` com a sessão já ativa (vira Resume) | nenhum |
| `ReplaceScene` / `SceneLoader` durante o Play | só os eventos de cena |
| `BakeNavigation` | nenhum |
| Editor fechado ou módulo descarregado em Play | nenhum, a menos que passe por `applyStop` (conferir) |

Os eventos são enviados na thread principal. No Editor com `SetDeferModeChanges`, saem de
`FlushPending`, antes dos sistemas.

## Risco principal: assinar tarde

Os eventos informam **transições**, não o estado atual. Um ouvinte pode perder o `PlayStarted`:

- o Freyr constrói os sistemas dentro de `Registry::Update`, depois do `Flush` do início do quadro;
  uma assinatura feita no construtor só passa a valer no `Flush` do `Update` seguinte;
- o runtime publicado chama `Play()` em `RuntimeApplication`, na inicialização, antes do
  primeiro `Update`: os sistemas ainda não existem e o evento se perde, mesmo com `Flush`;
- um módulo recarregado durante o Play assina depois do início.

Regra a documentar: o sistema que depende do estado lê `IsPlaying()` para o valor inicial e usa os
eventos para as mudanças. A etapa 1 confirma em que momento os sistemas são construídos. Fazer
`Flush` antes de enviar o evento cobre os sistemas já construídos. Para o runtime seria preciso
também adiar o `Play()` para depois do primeiro `Update`; avaliar se esse quadro em modo de Edição é
aceitável.

## Etapas

1. **Investigar**: a ordem entre o primeiro `Update` e o `Play()` no Editor, na janela de Play e no
   runtime. Conferir os caminhos que encerram o Play sem `applyStop`.
2. **Testes que falham** (`test/Engine/Scene/`):
   - um Play e um Stop enviam um evento cada, com o mesmo `session`;
   - no `PlayStarted`, `IsPlaying()` é verdadeiro;
   - no `PlayStopped`, `IsPlaying()` é falso e a cena de Edição já foi restaurada;
   - Pause, Resume, Step, Play repetido e Stop fora do Play não enviam nada;
   - com modos adiados, o evento só sai no `FlushPending`;
   - ordem no Stop: `SceneUnloading`, `SceneLoaded`, `PlayStopped`;
   - um handle destruído não recebe mais eventos.
3. **Implementar**: criar o header e os dois `SendEvent` em `SceneSimulationState.cpp`. O construtor
   já recebe o registry.
4. **Módulos**: conferir que o header entra no SDK e que descarregar um módulo com ouvintes não
   deixa callback apontando para a biblioteca fechada (`GameplayModuleHost::unloadOneUnlocked` já
   faz `Flush`). Não se espera mudar `FRIGGA_MODULE_ABI_VERSION`, pois nenhum layout muda.
5. **Documentar** em `docs/`, com o exemplo e a regra do estado inicial.

## Critérios de aceite

- Os testes da etapa 2 passam, junto com o restante da suíte.
- Um módulo externo assina os dois eventos usando apenas o SDK.
- O comportamento no Editor, na janela de Play e no runtime publicado está descrito na
  documentação.

## Fora do escopo

- Mudanças no Freyr ou em `fr::System`.
- Interface `IPlayModeListener` ou classe base `fg::System`: exigiriam que a Frigga enumerasse os
  sistemas. Reavaliar se muitos sistemas precisarem de ordem garantida entre si.
- Eventos de Pause e Resume.

## Próximo passo: adiar para o sistema depender só do evento

**Estado**: direção escolhida, não implementada.

Adiar o `Play()` no runtime não basta: no Editor, os pipelines `Simulation` e `Main` só rodam em
Play, então os seus sistemas continuam sendo criados depois dele. A proposta é adiar o **envio de
`PlayStarted`**, e não o `Play()`:

1. `applyPlay` marca o evento como pendente;
2. o primeiro `Registry::Update` em Play cria os sistemas, que assinam;
3. depois desse `Update`, o host faz `Flush` dos eventos e envia `PlayStarted`.

Vale para Editor, janela de Play e runtime, que precisam chamar esse passo depois do `Update`. Custo:
um sistema pode rodar um quadro em Play antes de receber o evento. Um `Stop` antes do envio cancela
o evento e não envia `PlayStopped`.

Módulo recarregado durante o Play: fica fora, e a consulta a `IsPlaying()` continua sendo a regra
para esse caso. Reenviar o evento a todos duplicaria o aviso nos sistemas que não recarregaram.

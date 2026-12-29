# Plano: personagem reexecutável na interface física

Pré-requisito da predição descrita em `docs/networking-plan.md` (§3.6, fase 7). Não depende de rede e
pode começar já. Nada foi implementado ainda; o que depende de teste está marcado como **a validar**.

## 1. Problema

A predição precisa reexecutar vários ticks **de um personagem** no mesmo frame, sem mover o resto do
mundo. Hoje isso é impossível:

- O personagem é um corpo `Dynamic` com rotação travada. `Physics::MoveCharacter` só define a velocidade;
  quem move é `PhysicsSystem::Update` do Jolt, que avança **todos** os corpos.
- Salvar e restaurar o corpo não resolve: para reexecutar 10 ticks, seria preciso simular o mundo 10
  vezes.

Já existiu um personagem independente (`CharacterVirtual`). O commit `07a3d27` o removeu para cortar custo
por entidade, listeners, interpolação própria e a sincronização de um corpo de presença. O plano precisa
trazer a capacidade de volta **sem** trazer esses custos para quem não a usa.

## 2. Opções

| Opção | A favor | Contra |
|---|---|---|
| A. Reexecutar o mundo inteiro | Interação exata com objetos dinâmicos | Custo multiplicado pelos ticks; exige salvar o mundo todo e alta precisão entre máquinas |
| B. Manter `Dynamic` e só suavizar a correção | Nenhuma mudança | Não é predição: com 150 ms, o jogador sente atraso ou é puxado a todo momento |
| C. Movimento cinemático próprio com `CapsuleCast` | Controle total | Reimplementa rampas, degraus e deslizamento, que o Jolt já resolve |
| **D. `CharacterVirtual` opcional por entidade** | Avança sozinho, feito para isso; a versão antiga está no histórico | Personagem não recebe forças do mundo automaticamente |

**Escolha: D, como opção.** `Dynamic` continua o padrão para NPCs e jogos sem predição.

### Diferenças em relação à versão removida

| Custo antigo | Como evitar |
|---|---|
| Corpo de presença separado, sincronizado pelo ECS | Usar o *inner body* do próprio Jolt, movido por ele |
| Handle e API paralelos | Reusar `PhysicsBodyHandle`: o handle do personagem é o do inner body |
| Interpolação própria | O inner body já entra nas amostras de pose existentes |
| `CharacterVsCharacter` | Desnecessário: um personagem colide com o inner body do outro |
| Todo personagem pagava | Só entidades com `CharacterComponent` |

## 3. API

### Componente da engine

```cpp
/// Presença = personagem virtual. Forma, massa e camadas continuam no RigidBodyComponent.
struct FRI_API CharacterComponent
{
    float maxSlopeDegrees      = 45.0f;
    float stepHeight           = 0.4f;  // 0 desliga degraus
    float stickToFloorDistance = 0.5f;  // 0 desliga
    float maxPushForce         = 100.0f;
};
```

Fica na engine, e não no módulo `charactermovement`, para a física não precisar procurar um componente de
usuário por nome, como faz hoje com `CharacterControllerComponent`.

### `IPhysicsWorld`

```cpp
/// Tudo que define o personagem entre dois ticks. Sem ponteiros nem ids do Jolt: pode ir para a rede.
struct FRI_API CharacterState
{
    fra::Vec3 position {};
    fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};
    fra::Vec3 velocity {};
    CharacterGroundState ground = CharacterGroundState::InAir;
};

enum class CharacterStepMode : std::uint8_t
{
    Live,   // empurra corpos e emite contatos
    Replay, // só move o personagem: sem impulsos e sem eventos
};

virtual PhysicsBodyHandle CreateCharacter(const PhysicsCharacterDesc &desc);
virtual bool GetCharacterState(PhysicsBodyHandle handle, CharacterState &out) const;
virtual bool SetCharacterState(PhysicsBodyHandle handle, const CharacterState &state);
/// Avança só este personagem. Não consome o acumulador nem move outros corpos.
virtual bool StepCharacter(PhysicsBodyHandle handle, const fra::Vec3 &velocity, float deltaTime,
                           CharacterStepMode mode, CharacterState &out);
```

- Não são virtuais puras, seguindo `IsJointValid`: os mundos falsos dos testes continuam compilando.
- `PhysicsCharacterDesc` já existe, hoje quase sem uso. `PhysicsCharacterHandle` e
  `PhysicsCharacterShapeDesc` não têm uso e saem.
- `DestroyBody`, `SetTransform`, `GetTransform` e as velocidades reconhecem o handle de personagem e agem
  no `CharacterVirtual`, nunca direto no inner body.

### Fachada `Physics`

```cpp
bool StepCharacter(fr::Entity entity, const fra::Vec3 &velocity, float deltaTime,
                   CharacterStepMode mode = CharacterStepMode::Live);
bool GetCharacterState(fr::Entity entity, CharacterState &out) const;
bool SetCharacterState(fr::Entity entity, const CharacterState &state);
```

`IsCharacterGrounded`, `GetCharacterGroundInfo`, `TeleportCharacter` e `SetCharacterFacing` valem para os
dois tipos. `MoveCharacter` em personagem virtual guarda a velocidade, e o `PhysicsSystem` executa um
passo por tick. Quem chama `StepCharacter` no tick assume o controle, e o passo automático não se
repete. Assim NPCs funcionam sem rede.

### Por que não expor `SaveState` do Jolt

`CharacterVirtual::SaveState` grava ids de corpos e contatos, que só valem dentro do mesmo processo. A
reconciliação sempre parte do estado do **servidor**, então esse formato nunca seria usado.

## 4. Regras de funcionamento

**O passo é função do estado.** `CharacterVirtual` guarda contatos do tick anterior e os usa no início do
seguinte. Um estado vindo da rede não os traz. `SetCharacterState` chama `RefreshContacts` para
reconstruí-los. **Validado na F1:** só isso não bastou. No degrau, o caminho original lia `OnGround` e o estado
restaurado lia `OnSteepGround` (cerca de 2 mm de erro). Por isso `StepCharacter` chama `RefreshContacts` no
início de todo passo, ao custo de uma consulta de colisão a mais; a F4 mede esse custo.

**Gravidade.** `CharacterVirtual` não integra queda livre. `StepCharacter` soma a gravidade quando o
personagem está no ar, para o módulo não duplicar a conta. A gravidade passada ao `ExtendedUpdate` serve
só para pressionar o objeto em que ele pisa.

**Plataformas móveis.** No chão, a velocidade horizontal do apoio vai para `CharacterState::platformVelocity`
e é somada à velocidade pedida; no ar, o valor é mantido, então o pulo conserva o embalo. Só carrega o
personagem quem se move por velocidade, não por `SetTransform`.

**Passo automático.** `SetCharacterMovement` faz o mundo mover o personagem a cada tick fixo. Um
`StepCharacter` em modo `Live` assume o tick. Chamadas de personagem e de alvo cinemático são protegidas
por um mutex, porque o `PhysicsSystem` usa várias threads.

**Ordem no tick.** Rede recebe → comandos chamam `StepCharacter` → `PhysicsSystem` avança o mundo → rede
envia. O personagem se move contra o mundo do fim do tick anterior, nos dois lados.

**Reexecução.** Usa o mundo **atual** do cliente. Geometria estática é igual nas duas pontas, e é o caso
comum. Plataformas móveis e outros jogadores podem gerar correções; medir antes de guardar o histórico
das plataformas.

**Sem efeitos no `Replay`.** O listener define `mCanReceiveImpulses = false` e descarta eventos. Sem isso,
reexecutar 10 ticks empurraria uma caixa 10 vezes.

**Apresentação.** Só a pose final do tick entra nas amostras. `SetCharacterState` por correção não pode
passar pelo caminho de teleporte de `SetTransform`, que zera a interpolação. A diferença visual vira um
deslocamento da malha, reduzido aos poucos pela camada de rede.

**Tempo de vida.** `Clear()` percorre e destrói todos os corpos do Jolt. Precisa destruir os personagens
antes, ou o destrutor deles removeria o inner body pela segunda vez.

**Padding.** O inner body fica deslocado em relação à posição do personagem. A pose do ECS vem de
`CharacterVirtual::GetPosition()`.

**Precisão entre máquinas.** Não se exige igualdade de bits, só ficar dentro da tolerância. Se cliente
Windows e servidor Linux gerarem correções demais, medir com `CROSS_PLATFORM_DETERMINISTIC` do Jolt.

## 5. Código afetado

| Arquivo | Mudança |
|---|---|
| `IPhysicsWorld.hpp`, `PhysicsTypes.hpp` | Tipos e métodos da §3 |
| `JoltPhysicsWorld.cpp` | Mapa handle → personagem, listener, passo, ciclo de vida. Partir de `git show 07a3d27^`, sem copiar inteiro |
| `Physics.cpp` | Fachada; `EnsureBody` cria personagem quando há `CharacterComponent`; `SetCharacterShape` passa a valer em tempo real para eles |
| `PhysicsSystem.cpp` | Passo automático e coleta de pose; não empurrar pose cinemática para personagens |
| `SceneSimulationState.cpp` | `buildPhysicsWorld` cria personagens; não forçar `Dynamic` nem trava de rotação quando há `CharacterComponent` |
| `SceneRenderer.cpp`, `Physics::GetPresentedPosition` | Interpolar também personagens; hoje só aceitam `Dynamic` |
| `NavigationSystem.cpp` | Agentes com personagem usam `MoveCharacter` |
| `Frigga.cpp`, serialização, inspector, `ColliderDebugDraw.cpp` | Registrar, salvar, editar e desenhar o componente |

Formato de cena e ABI do SDK sobem uma versão. Cenas antigas não mudam de comportamento.

### Módulo `charactermovement`

O sistema atual não serve para multiplayer: procura entidades chamadas `"Player"` e `"Main Camera"`, lê o
input direto e roda na `Main`, na taxa da tela.

- Extrair `StepLocomotion(state, command, settings, deltaTime)`, função pura usada por servidor, cliente e
  reexecução.
- `MoveCommand{move, yaw, jump}`: a direção da câmera vai no comando, já que o servidor não tem câmera.
- Escolher o personagem por componente e dono, não por nome.
- Mover para a `Simulation`.
- **Bordas de input por tick:** `WasPressed` vale por um frame de tela. A 144 Hz, um pulo pode cair em um
  frame sem tick e se perder; a 30 Hz, pode contar em dois ticks. `Input` ganha
  `WasPressedThisTick`, que segura a borda até o próximo tick e a consome uma vez.

### Consultas para lag compensation (fase 8 da rede)

- `QueryFilter` ganha filtro por tipo de corpo, para o raio parar só na geometria estática.
- `RaycastShape(forma, pose, origem, direção)` testa uma hitbox em uma pose passada, sem criar corpo.

### Defeito existente a corrigir junto

`Physics::GetCharacterGroundInfo` usa 45° fixos e ignora o `maxSlopeDegrees` do personagem.

## 6. Fases

### F1: núcleo (implementada)
Interface, `JoltPhysicsWorld` e fachada, sem componente de cena.
- **Aceite, em testes:**
  - `StepCharacter` não altera a pose de nenhum outro corpo nem o acumulador.
  - Voltar ao estado do tick N e reexecutar M ticks dá o mesmo resultado do caminho original, dentro de
    1 mm, em piso, rampa, degrau, parede e queda.
  - `Replay` não empurra caixas nem emite eventos; `Live` faz os dois.
  - `Raycast` acerta o personagem e devolve sua entidade; sensor estático detecta entrada e saída.
  - `Clear()` com personagens vivos não falha com sanitizers.

### F2: integração com a cena (implementada; NPC e Editor conferidos só por revisão)
Inclui trocar, no `PhysicsSystem`, o `SetTransform` dos corpos cinemáticos por movimento cinemático do Jolt
(`MoveKinematic`), para que plataformas tenham velocidade e carreguem personagens. Teleportes continuam com
`SetTransform`.

`CharacterComponent`, criação, serialização, inspector, renderização, navegação e desenho do colisor.
- **Aceite:** Play e Stop restauram a cena; movimento sem tremor a 144 Hz; NPC com navegação anda; cenas
  existentes passam nos mesmos testes, sem mudança.

### F3: locomoção por comando (implementada; o módulo só foi conferido por compilação e revisão)
`StepLocomotion`, `MoveCommand`, `WasPressedThisTick` e migração do módulo para a `Simulation`.
- **Aceite:** um pulo por toque a 30, 60 e 144 Hz; a mesma sequência de comandos produz a mesma trajetória
  no host headless.

### F4: medição
Benchmark de 1, 16 e 100 personagens por tick e de uma reexecução de 12 ticks (150 ms mais folga), em
comparação com o corpo `Dynamic`.
- **Aceite:** números registrados; a reexecução de um jogador cabe em 1 ms na máquina de referência. Acima
  disso, espalhar ou limitar a reexecução antes da fase 7 da rede.

F1 e F2 não dependem de rede. F3 usa o comando como struct comum; `NetworkCommands` só passa a transportá-lo
na fase 4 da rede.

## 7. Limitações aceitas

- Explosões e forças não movem o personagem virtual sozinhas; o jogo soma a velocidade desejada. `AddImpulse`
  é convertido em velocidade pela massa.
- Personagens se bloqueiam, mas não se empurram.
- Juntas ligadas a personagens não são suportadas. Quem precisa delas usa `Dynamic`.
- Empurrar objetos dinâmicos é decidido pelo servidor; o cliente vê o objeto reagir com atraso.
- Veículos e outros corpos dinâmicos continuam sem predição.

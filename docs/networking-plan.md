# Plano: rede (GameNetworkingSockets) e publicação de cliente/servidor

Objetivo: o autor do jogo escolhe o estilo de rede (coop P2P, cliente/servidor dedicado, LAN) por
configuração, usa a mesma API de gameplay em todos eles e publica cliente e servidor separados.

Nada aqui foi implementado ou compilado ainda. O que depende de teste está marcado como **a validar**.

## 1. Decisões

| Tema | Decisão | Motivo |
|---|---|---|
| Organização | **Um projeto com vários targets**, e módulos marcados `shared`, `client` ou `server` | Ver §2 |
| Transporte | GNS, privada dentro de `Frigga` | Headers da GNS e do protobuf não chegam ao SDK; estado global único |
| Modelo | Servidor autoritativo com snapshots, em todos os modos | Um só caminho de código. Lockstep exigiria física determinística, e o Jolt está sem `CROSS_PLATFORM_DETERMINISTIC` |
| Coop P2P | Estrela: um jogador é o host e roda servidor + cliente | O gameplay não distingue host de servidor dedicado |
| Servidor | Host headless, sem janela, GPU nem áudio | Hoje o runtime sempre cria janela e renderer |
| Tick | Pipeline `Simulation`, fixa em 60 Hz; envio configurável de 10 a 60 Hz (padrão 20) | A física já roda nessa taxa; o que pesa na banda é o envio |

Fora da primeira versão: malha P2P completa, lockstep/rollback, migração de host, chat de voz, navegador
e consoles.

## 2. Estrutura do projeto

### Opções avaliadas

| Opção | A favor | Contra |
|---|---|---|
| A. Dois projetos Frigga (`MyGameClient`, `MyGameServer`) | Isolamento máximo | Duplica cenas, prefabs, `ecs.json` e componentes. Qualquer divergência quebra o protocolo. O Editor abre um projeto por vez |
| B. Um projeto, `#ifdef SERVER` | Simples | O binário do cliente depende de disciplina para não levar código de servidor; compila tudo duas vezes |
| **C. Um projeto, módulos por lado, vários targets** | Conteúdo único, separação real por biblioteca, publicação independente | Exige mudar o formato do projeto e a publicação |

**Escolha: C.** Ela entrega a separação que se busca com projetos distintos: cada lado é um projeto CMake
próprio dentro de `Modules/`. O que continua único é o que precisa ser idêntico nas duas pontas.

### Layout

```
MyGame/
  frigga.project            # v7: módulos com "side" + lista de targets
  network.json              # preset e ajustes de rede
  ecs.json  input.json  graphics.json
  Scenes/  Resources/
  Modules/
    gameplay/               # side: shared  -> componentes, mensagens, simulação
      include/gameplay/     #   headers que client/ e server/ podem usar
    client/                 # side: client  -> HUD, câmera, efeitos, input
    server/                 # side: server  -> regras, spawn, persistência, anti-cheat
```

```json
{
  "formatVersion": 7,
  "modules": [
    { "id": "gameplay", "side": "shared" },
    { "id": "client",   "side": "client" },
    { "id": "server",   "side": "server" }
  ],
  "targets": [
    { "name": "client", "type": "client", "executable": "MyGame" },
    { "name": "server", "type": "server", "executable": "MyGameServer", "scene": "Scenes/arena.json" }
  ]
}
```

| `type` | Módulos carregados | Host | Uso |
|---|---|---|---|
| `game` | shared + client + server | com janela | Single-player e coop P2P (qualquer jogador pode ser host) |
| `client` | shared + client | com janela | Cliente de servidor dedicado |
| `server` | shared + server | headless | Servidor dedicado |

Um projeto pode ter os três. Projeto novo de single-player continua simples: módulo `gameplay` e um
target `game`.

**Regra entre módulos:** `client` e `server` usam só os *headers* de `shared`
(`frigga_add_module(client USES gameplay)` adiciona apenas o include). Não há link entre módulos: o hot
reload carrega cópias renomeadas das bibliotecas, e um link apontaria para o arquivo antigo. A
comunicação passa por componentes, mensagens e serviços do DI. O Freyr registra tipos por nome, então
o mesmo componente visto por dois módulos deve ter um id só (**a validar** com teste de dois módulos).

## 3. API pública

Tudo em `include/Frigga/Network/`, com `FRI_API`, sem nenhum tipo da GNS.

### 3.1 Escolher o estilo de rede

`network.json` (editável no Editor), com possibilidade de sobrescrever em código ou na linha de comando:

```json
{
  "version": 1,
  "preset": "coop-p2p",
  "maxPlayers": 4,
  "sendRateHz": 20,
  "interpolationMs": 100,
  "maxSnapshotBytes": 1200,
  "bandwidthPerClientKbps": 256,
  "interest": { "radius": 100, "hysteresis": 10, "nearHz": 60, "farHz": 10 },
  "lagCompensation": { "historyMs": 1000, "maxRewindMs": 250 },
  "port": 27015,
  "p2p": { "rendezvous": "rendezvous.example.com:27016", "stun": ["stun.example.com:3478"], "turn": [] }
}
```

| Preset | Topologia | Conexão | Movimento do próprio jogador | Target |
|---|---|---|---|---|
| `offline` | nenhuma | nenhuma | local | `game` |
| `lan` | host-jogador | IP direto | autoridade do dono | `game` |
| `coop-p2p` | host-jogador | código de sala + ICE | autoridade do dono | `game` |
| `dedicated` | servidor | IP direto | autoridade do servidor + predição | `client` + `server` |

O preset só define valores padrão; cada campo pode ser trocado. A autoridade do dono é mais simples e
responsiva, mas confia no cliente: serve para coop, não para jogo competitivo.

### 3.2 Sessão

```cpp
class FRI_API NetworkSession // singleton do DI
{
  public:
    NetResult Host(const HostOptions &options = {});  // host-jogador ou servidor dedicado
    NetResult Join(const JoinTarget &target);         // Address{"1.2.3.4", 27015} ou RoomCode{"K7QF2"}
    void      Leave(std::string_view reason = {});
    void      Kick(PlayerId player, std::string_view reason);

    [[nodiscard]] SessionState  State() const;        // Offline, Connecting, Loading, Active, Failed
    [[nodiscard]] bool          HasAuthority() const; // true no host, no servidor e offline
    [[nodiscard]] bool          IsHeadless() const;
    [[nodiscard]] PlayerId      LocalPlayer() const;  // inválido no servidor dedicado
    [[nodiscard]] std::span<const PlayerInfo> Players() const;
    [[nodiscard]] NetStats      Stats(PlayerId player) const; // ping, jitter, perda, banda, correções
    [[nodiscard]] std::string   RoomCode() const;

    NetResult Reconnect();     // retoma o PlayerId dentro do prazo de tolerância
    NetResult DiscoverLan();   // resultados chegam no evento LanSessionFound
};
```

Eventos do Freyr na thread principal: `PlayerJoined`, `PlayerLeft`, `SessionStateChanged`.
Offline, `HasAuthority()` é `true` e as mensagens voltam localmente. Assim o mesmo código roda em
single-player.

### 3.3 Cobertura

| Necessidade | API | Seção | Fase |
|---|---|---|---|
| Cliente/servidor autoritativo, validação | `NetworkCommands`, `HasAuthority()` | 3.5, 3.6 | 4 |
| Mensagens / RPC | `NetworkMessages` | 3.5 | 3 |
| Sincronização de estado | `.Replicated<T>()` | 3.4 | 4 |
| Interpolação | `NetworkTransformComponent` | 3.5 | 4 |
| Serialização binária e compressão | Anotações, `NetWriter` / `NetReader` | 3.4 | 4 |
| Delta compression | Automática | 4 | 5 |
| Área de interesse | `InterestComponent`, `IInterestPolicy` | 3.8 | 5 |
| Predição e reconciliação | `.Predicted<T>()` | 3.6 | 7 |
| Lag compensation | `LagCompensation` | 3.7 | 8 |
| Limite de taxa e anti-cheat | Opções de registro, `SuspiciousActivity` | 3.9 | 3 a 5 |
| Métricas | `NetStats` | 3.2 | 3 |
| Relógio sincronizado | `NetworkTime` | 3.5 | 4 |
| Troca de dono, entrada tardia | `NetworkReplication` | 3.5 | 4 |
| Reconexão, descoberta em LAN | `NetworkSession` | 3.2 | 6 |

### 3.4 Registro e serialização

```cpp
struct Health
{
    [[=fg::net::Range{0.0f, 100.0f, 0.1f}]] float current = 100.0f; // mín, máx, precisão -> 10 bits
    [[=fg::net::Skip{}]] float uiFlash = 0.0f;                      // não vai para a rede
};

FRI_MODULE(module)
{
    module.Component<Health>()
          .Replicated<Health>()                                   // servidor -> quem enxerga a entidade
          .Component<Ammo>()
          .Replicated<Ammo>({.audience = fg::NetAudience::Owner}) // só para o dono
          .Component<PawnState>()
          .Predicted<PawnState>()                                 // replicado + reconciliado no dono
          .Command<MoveCommand>()
          .Message<OpenDoor>({.from = fg::NetSide::Client, .reliable = true, .maxPerSecond = 5})
          .System<MovementSystem>(fg::kSimulationPipelineName);
}
```

O leitor e o escritor binários são gerados por reflection C++26. As anotações escolhem os bits por
**precisão desejada**, e não por "16 bits". Sem anotação, o valor vai inteiro. Anotações em campos já
foram testadas com o GCC 16.2.1 local; no Clang, **a validar**.

- **Tipos:** `UserComponentReflection.hpp` hoje não aceita quaternion, enum, array nem struct aninhada. O
  serializador de rede precisa de todos, com tamanho máximo obrigatório em strings e listas.
- **Quaternion:** *smallest-three* em 32 bits por padrão.
- **Casos especiais:** `NetSerializer<T>` pode ser especializado com `NetWriter` e `NetReader`, que são
  públicos. O leitor verifica limites e nunca lança exceção: dado inválido descarta o pacote.
- **Hot reload:** as operações ficam em `NetworkTypeRegistry` e saem em `detachOps`.

### 3.5 Entidades, estado e mensagens

```cpp
// Só a autoridade cria, destrói e troca o dono.
if(mSession->HasAuthority())
{
    const auto pawn = mReplication->Spawn("Prefabs/Player.prefab", {.owner = player, .position = spawn});
    mReplication->SetOwner(vehicle, player);
}

// O remetente vem da conexão, nunca do conteúdo.
mMessages->On<OpenDoor>([&](PlayerId from, const OpenDoor &message) { /* validar e aplicar */ });
mMessages->SendToServer(OpenDoor{.door = door});
mMessages->SendTo(player, Welcome{});
mMessages->SendToAll(RoundStarted{});
mMessages->SendToRelevant(entity, Explosion{}); // só para quem enxerga a entidade
```

- `NetworkIdentityComponent` (`NetworkId`, dono, autoridade) marca entidades da cena no inspector.
- `NetworkTransformComponent` sincroniza a pose: precisão, modo (interpolar, extrapolar por tempo
  limitado ou aplicar direto) e distância de teleporte, acima da qual não interpola.
- `NetworkTime` expõe o tick do servidor e o tick de apresentação. Toda a rede usa **ticks**; relógios
  locais de máquinas diferentes não são comparáveis.

### 3.6 Comandos, predição e reconciliação

```cpp
// Cliente dono: envia a intenção, não a posição nem o deltaTime.
mCommands->Submit(pawn, MoveCommand{.move = axis, .jump = jump});

// Shared: registrado uma vez. Roda no servidor, na predição do dono e na reexecução.
mMove = mCommands->OnSimulate<MoveCommand>(
    [&](fr::Entity pawn, const MoveCommand &command, const SimulateContext &context) {
        const auto velocity = StepLocomotion(pawn, command, context.deltaTime); // dt fixo do tick
        mPhysics->StepCharacter(pawn, velocity, context.deltaTime, context.stepMode); // Live ou Replay
        if(!context.replaying) PlayFootstep(pawn);       // efeitos não se repetem
    });
```

É um callback registrado, e não uma iteração dentro de `Update`, porque a reconciliação precisa executar
o mesmo código várias vezes no mesmo frame.

1. O cliente numera cada comando, aplica localmente e guarda comando e estado resultante.
2. Cada pacote repete os últimos comandos ainda não confirmados, para tolerar perda sem reenvio.
3. O servidor confere o dono, simula e devolve o estado com o número do último comando processado.
4. Se o estado previsto naquele tick difere além da tolerância, o cliente volta ao do servidor e reexecuta
   os pendentes. Se coincide, nada acontece.
5. A correção é aplicada de uma vez na simulação e suavizada só na **malha**. Erros grandes teleportam.

Sem `.Predicted`, o mesmo código funciona, com a latência visível. Com autoridade do dono (coop), a pose
passa por `MovementLimits{maxSpeed, tolerance}` no host; ao ser recusada, volta a pose autoritativa.

### 3.7 Lag compensation

```cpp
// Servidor, dentro de OnSimulate: vê o mundo como o atirador via naquele comando.
const auto hit = mLag->Raycast(context, origin, direction, 100.0f);
if(hit.hit) ApplyDamage(hit.entity, 25.0f);
```

`LagCompensatedComponent` lista as hitboxes (esfera, cápsula ou caixa) da entidade. O servidor grava as
poses por tick e oferece `Raycast` e `SphereCast`.

- **Instante:** é o tick de apresentação enviado com o comando, conferido contra a latência medida e
  limitado por `maxRewindMs`. O cliente não escolhe livremente quanto voltar.
- **Pose:** interpolada entre os dois ticks vizinhos, igual ao que o cliente desenhou.
- **Física:** usa `RaycastShape` e o filtro de corpos estáticos de `docs/physics-character-plan.md`.
- **Resultado:** o acerto mais próximo, ignorando o atirador e bloqueado pela geometria estática. O mundo
  do Jolt não é rebobinado; obstáculos dinâmicos contam na posição atual.
- **Limite:** não há hitbox por osso enquanto o servidor não avaliar animação (§5).

### 3.8 Área de interesse

| Modo de `InterestComponent` | Quem recebe |
|---|---|
| `Always` | Todos (placar, estado da partida) |
| `Owner` | Só o dono |
| `Distance` (padrão) | Quem está no raio, com histerese para não piscar na borda |
| `Custom` | Decidido por `IInterestPolicy` (times, salas, visibilidade) |

A frequência cai com a distância, de `nearHz` a `farHz`. Ao sair do interesse, a entidade é removida no
cliente e volta com estado completo. O dono sempre enxerga suas entidades. Além de poupar banda, isso
evita enviar ao cliente posições que ele não deveria conhecer.

### 3.9 Segurança

- **No motor:** dono e lado do remetente, limites de tamanho e taxa, faixa das anotações, valores não
  finitos, no máximo um comando por tick (com pequena folga para jitter, contra speedhack) e tráfego
  cifrado.
- **No jogo:** regras como alcance, recarga e recursos, em `OnSimulate` e `On<T>`.
- **Sinalização:** violações geram o evento `SuspiciousActivity{player, kind, count}`. O jogo decide entre
  registrar, expulsar ou analisar; o motor só desconecta em abuso de protocolo.

Anti-cheat estatístico e de processo ficam a cargo do jogo ou de terceiros.

### 3.10 Pontos de extensão

- `ISignaling`: troca a sinalização padrão pela de um lobby próprio ou da Steam.
- `IConnectionAuthenticator`: valida o token do jogador na entrada do servidor.
- `IInterestPolicy`: define a visibilidade.
- `NetSerializer<T>`: formato binário próprio para um tipo.

O `INetTransport` fica interno, com dois backends: GNS e loopback em memória, este para testes
determinísticos com perda e latência simuladas.

## 4. Funcionamento interno

**Tick.** `NetworkReceiveSystem` é o primeiro da `Simulation`, e `NetworkSendSystem`, o último.
`EnforceBuiltinGameLoop` e `IsEngineSystemLabel` passam a garantir essa ordem mesmo com um `ecs.json`
antigo. Ao receber, aplica snapshots e executa os `OnSimulate`, antes da física; ao enviar, monta os
deltas. A GNS usa a própria
thread, mas os callbacks são tratados na principal.

**Entrada na sessão.** Conectar → handshake (versão do protocolo, hash dos tipos replicados, hash da
cena, token) → carregar a cena → estado inicial → `Active`. Um hash diferente recusa a conexão com
mensagem clara, em vez de corromper dados depois.

**Identidade.** Id do ECS nunca vai para a rede. Entidade criada em jogo recebe `NetworkId` do servidor;
entidade da cena usa sua posição no arquivo, segura porque o hash da cena já foi conferido.
Internamente o mapa guarda `fr::EntityHandle`, pois ids são reciclados. `EntityRef` é convertido na
serialização.

**Detecção de mudança.** O Freyr não tem rastreamento de alterações por componente. A primeira versão
quantiza cada componente uma vez por envio e compara com a base de cada cliente. O custo cresce com
entidades relevantes × clientes, então entra em benchmark antes de otimizar.

**Delta.** A base é o último estado **confirmado** pelo cliente, não o último enviado: se um pacote se
perde, a mudança volta no próximo. Cada componente leva uma máscara dos campos alterados, e o estado
completo usa o mesmo formato com todos os bits ligados.

**Montagem dos pacotes.** Várias atualizações vão juntas em pacotes de até 1200 bytes, cada um
decodificável sozinho. Se não couber tudo na banda do cliente, vai primeiro o que tem maior prioridade;
o que ficou de fora acumula prioridade e não passa fome.

**Aplicação no cliente.** Entidades remotas são interpoladas, e seus corpos dinâmicos viram cinemáticos.
`Spawn` e `Despawn` vão no canal confiável; estado vai no não confiável. Um snapshot de entidade ainda
desconhecida espera o `Spawn`.

**Cena e pausa.** Só a autoridade chama `SceneLoader::Request`; os clientes acompanham e avisam quando
terminam. Pausa e passo a passo ficam bloqueados com sessão ativa.

**Entrada não confiável.** Tudo que chega da rede passa por leitura com limites, tamanho máximo de
string e lista, taxa máxima por conexão e verificação de dono. O decodificador recebe fuzzing.

**Segurança da conexão.** A GNS cifra o tráfego, mas sem certificados isso não prova quem está do outro
lado. Servidor dedicado público precisa de `IConnectionAuthenticator` e, para resistir a interceptação
ativa, de certificados.

## 5. Host headless

Dividir `FriggaExtension` em duas:

- `FriggaCoreExtension`: componentes, `Simulation`, `Main`, física, navegação, cena, módulos e rede.
- `FriggaExtension`: core + Freya, renderer, áudio, animação, GUI e a pipeline `Render`.

`AbstractApplication` depende de janela e renderer. O servidor usa um `HeadlessApplication` novo, com
laço de tick fixo por relógio monotônico, `FrameDispatcher`, `SceneLoader` e parada limpa em
SIGINT/SIGTERM.

O que o código atual já permite e o que falta:

| Peça | Situação |
|---|---|
| `Scene` | Os testes já a criam com `Renderer` e `Window` nulos |
| `Input` | Já aceita `EventManager` nulo; módulos que o injetam continuam funcionando |
| `AssetRegistry` | Tem modo `Catalog` sem GPU, **mas** nele um modelo vira um submesh vazio, sem geometria |
| Mesh colliders | **Quebrariam no servidor** por causa do item acima. Ler posições e índices na CPU sem `MeshPool` |
| Áudio | Criar `NullAudioEngine` |
| Animação | `AnimationSystem` exige renderer. Na primeira versão, eventos de animação e ossos não existem no servidor; documentar |
| Módulos | `LoadAll` retorna sucesso se *algum* módulo carregar. O servidor precisa de modo estrito |

**Limite conhecido:** `libFrigga.so` depende de `libFreya`, `libSDL3` e `libvulkan.so.1`. O servidor não usa
GPU, mas a máquina ainda precisa do loader do Vulkan. Separar `FriggaCore` de `FriggaClient` em
bibliotecas distintas resolve, porém os tipos matemáticos do Freya aparecem em quase todos os headers.
Fica para a fase 9, se o tamanho ou a dependência incomodarem.

## 6. Publicação

Problema atual: `frigga_install_game` copia **toda** biblioteca encontrada no diretório de build. Com
módulos por lado, o código do servidor iria junto no cliente.

1. **CMake:** `frigga_add_game` vira `frigga_add_target(<nome> TYPE game|client|server MODULES ...)`.
   Cada target instala só seus módulos, em um componente próprio
   (`cmake --install --component <target>`).
2. **Pipeline:** `Options` ganha `targets`. Validate, Configure e Build rodam uma vez; Install, Cook,
   Stage, Bake e Finalize rodam por target. A troca atômica cobre o conjunto: ou todos saem, ou nenhum.
3. **Manifesto:** o `frigga.project` publicado lista só os módulos do target. O `frigga-release.json`
   ganha `target` e o hash do protocolo, para conferir se cliente e servidor combinam.
4. **Cook do servidor:** sem texturas, áudio, fontes e shaders; modelos só quando usados em colisão.
5. **Bake de navmesh:** passa a usar o host headless, sem abrir janela durante a publicação.
6. **Verificação:** a publicação falha se um módulo `server` aparecer no pacote do cliente.

```bash
Editor --publish MyGame --out dist --target all      # dist/client e dist/server
Editor --publish MyGame --out dist --target server
```

**Limite:** a pipeline publica para o sistema em que roda. Servidor Linux a partir do Windows exige
publicar em Linux (CI, WSL ou container). O plano inclui um exemplo de workflow e um `Dockerfile` para
o servidor, não compilação cruzada.

## 7. Editor

- **Novo projeto:** Single-player, Coop P2P ou Cliente/servidor. Gera módulos, targets e `network.json`.
- **Project → Network:** preset, limites e validação.
- **Play multiplayer:** número de jogadores e modo (host ou servidor dedicado), com latência e perda
  simuladas. Reusa `LaunchPlayWindow`, que já abre o jogo em outro processo. Como hoje, essas janelas
  leem a cena salva em disco.
- **Publish:** seleção de targets.
- **Painel Network:** jogadores, ping, perda, banda por componente e entidades replicadas.
- **MCP:** `network_status` e sessão multiplayer em `runtime_start`.

## 8. Dependências

A GNS v1.6.1 precisa de protobuf (`protoc` e runtime da mesma versão) e de uma biblioteca de
criptografia.

- **protobuf:** fixar no FetchContent, estático e oculto. A partir da v22 ele traz o Abseil, então testar
  primeiro a série 21. Impedir que o CMake encontre o do sistema (aqui, 37.1).
- **Criptografia:** BCrypt no Windows, que vem com o sistema e está no CI da GNS; libsodium estática no
  Linux, para não depender da versão de OpenSSL do jogador. A interoperabilidade entre os dois backends
  é critério da fase 0. Se falhar, usar libsodium nos dois.
- **MinGW:** correções para MinGW já foram aceitas no projeto, mas o CI do Windows só usa MSVC.
  **É o maior risco do plano.**

## 9. Fases

Cada fase termina com testes passando em Linux e Windows (MinGW).

### Fase 0: prova de conceito da GNS (decide se o plano segue)
- Compilar GNS + protobuf com GCC 16 no Linux e MinGW no Windows, fora da engine.
- **Aceite:** Windows ↔ Linux trocam mensagens confiáveis e não confiáveis; a biblioteca carrega dentro de
  `Frigga` sem exportar símbolos do protobuf.
- **Se falhar no MinGW:** corrigir e enviar upstream, ou trocar o backend por yojimbo (sem P2P). A API da
  §3 não muda, mas o preset `coop-p2p` ficaria sem suporte.

### Fase 1: host headless
- Separar as extensões, criar `HeadlessApplication`, `NullAudioEngine`, geometria de colisão sem GPU e
  carregamento estrito de módulos.
- **Aceite:** uma cena com física, navmesh e mesh collider roda sem `DISPLAY` e sem GPU, com os mesmos
  contatos do host normal; SIGTERM encerra limpo.

### Fase 2: projeto v7 e publicação por target
- `side`, `targets`, `frigga_add_target`, migração v6 → v7, `--target`, templates e tela de publicação.
- Migração: módulos existentes viram `shared` e o projeto ganha um target `game`. Quem tem
  `CMakeLists.txt` próprio recebe aviso, pois esse arquivo é reescrito.
- **Aceite:** pacote do cliente sem módulo `server`; projeto v6 migrado publica como antes.

### Fase F: personagem reexecutável (física)
- Hoje o personagem é um corpo dinâmico que só se move junto com o mundo inteiro, então não pode ser
  reexecutado. Plano completo em `docs/physics-character-plan.md` (etapas F1 a F4).
- Não depende de rede. Precisa terminar antes da fase 7.

### Fase 3: transporte e sessão
- Módulo `FriggaNetwork`, backends GNS e loopback, `NetworkSession`, handshake, mensagens, `network.json`,
  `--listen` e `--connect`.
- **Aceite:** `lan` e `dedicated` conectam; versão ou cena diferente é recusada com o motivo; hot reload não
  deixa callbacks do módulo antigo.

### Fase 4: replicação
- Serializador, `NetworkIdentityComponent`, `NetworkTransformComponent`, spawn/despawn, troca de dono,
  comandos sem predição, `NetworkTime`, troca de cena e entrada tardia. Estado completo, sem delta.
  Sobe a versão do formato de cena.
- **Aceite:** com 5% de perda, 100 ms e pacotes fora de ordem, o estado converge; quem entra depois vê o
  mesmo mundo; ida e volta de todos os tipos dentro da precisão; fuzzing sem falhas.

### Fase 5: banda e relevância
- Delta sobre base confirmada, prioridade, limite por cliente, área de interesse e taxa por distância.
- **Aceite:** nenhum snapshot passa de 1200 bytes; perda de qualquer pacote não deixa campo desatualizado;
  entidade fora do raio não aparece no tráfego; benchmark com 1.000 entidades e 16 clientes registrado
  (banda e tempo de CPU por tick).

### Fase 6: coop P2P
- ICE, código de sala, reconexão, descoberta em LAN e servidor de rendezvous de referência (um executável
  pequeno sobre a própria GNS, sem dependência nova).
- **Aceite:** duas redes com NAT diferentes conectam; NAT simétrico funciona via TURN; queda curta retoma o
  mesmo jogador; host saindo encerra a sessão com aviso.
- **Custo para o jogo:** rendezvous e TURN precisam ser hospedados por quem publica. O TURN consome
  banda.

### Fase 7: predição e reconciliação
- **Depende da fase F.** `.Predicted<T>()`, reexecução com `CharacterStepMode::Replay` e suavização visual.
  `CharacterState` entra no estado previsto da entidade. Ressimular o mundo físico inteiro está fora do
  escopo.
- Ligar o `MoveCommand` do `charactermovement` ao `NetworkCommands`.
- **Aceite:** a 150 ms e 2% de perda, a resposta local é imediata; sem interferência externa não há
  correções; efeitos não se repetem na reexecução.

### Fase 8: lag compensation
- `LagCompensatedComponent`, histórico por tick, `Raycast` e `SphereCast`, desenho das hitboxes
  rebobinadas no Editor.
- **Aceite:** a 100 ms, mirar no que está na tela acerta alvo em movimento; parede bloqueia; um tick
  forjado é limitado a `maxRewindMs` e sinalizado.

### Fase 9: acabamento
- Play multiplayer, painel Network, MCP, `docs/networking.md`, dois projetos de exemplo (coop e
  dedicado) e, se necessário, a divisão `FriggaCore`/`FriggaClient`.

As fases 1, 2 e F são úteis sem rede e podem começar em paralelo à 0. Para ver algo jogável cedo, adiante
o Play multiplayer da fase 9 para logo depois da 3.

### Metas de desempenho

| Métrica | Meta | Como verificar |
|---|---|---|
| Latência | Boa experiência até 100 ms, jogável a 150 ms | Loopback com latência simulada |
| Tick | 60 Hz fixo | Tempo do tick do servidor no benchmark |
| Pacote de snapshot | Até 1200 bytes | Teste automático |
| Envio | 60 Hz perto, 10 Hz longe | Teste de relevância |

## 10. Quebras e versões

- `frigga.project` 6 → 7, formato de cena +1 na fase F e na 4, ABI do SDK +1 e `FRIGGA_MODULE_ABI_VERSION` +1.
- `frigga_add_game` e `frigga_install_game` saem, sem compatibilidade.
- **Corrigir antes:** `FormatVersion::SdkAbi` está em 23, mas `CMakeLists.txt` e `FriggaSdk.cmake` usam 24.

## 11. Decisões em aberto

1. **Steam:** se for alvo, `ISignaling` ganha uma versão Steamworks e o relay da Valve dispensa hospedar
   TURN. Isso muda a prioridade da fase 6.
2. **Escala:** a meta de teste é 16 jogadores. A área de interesse permite ir além, mas o limite real só
   sai do benchmark da fase 5.
3. **Primeiro estilo:** conexão por IP (LAN e dedicado) sai na fase 3, e coop pela internet na 6. Se o
   primeiro jogo for competitivo, fazer 7 e 8 antes da 6.

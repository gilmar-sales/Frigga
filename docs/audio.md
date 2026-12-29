# Áudio

Guia de uso: eventos em bancos, mixer, API de gameplay, zonas e música.

## Onde ficam os arquivos

| Arquivo | Conteúdo |
|---|---|
| `Resources/Audio/Banks/*.audiobank.json` | eventos |
| `Resources/Audio/mixer.audiomixer.json` | buses, efeitos, snapshots e parâmetros |
| `Resources/Audio/Clips/` | os arquivos de som (`.wav`, `.ogg`, `.mp3`, `.flac`) |

O Editor carrega os bancos e o mixer quando o projeto abre; o jogo publicado, na inicialização.
Sem arquivo de mixer vale o mixer padrão: `bus:/Master` com `SFX`, `Music`, `UI`, `Voice`,
`Ambience` e um retorno `Reverb`. O workflow **Audio** do Editor edita bancos e mixer.

Onde a API pede um evento, serve o caminho (`event:/SFX/Explosion`) ou o caminho de um clipe
relativo a `Resources/`.

## Eventos

```json
{
  "version": 2,
  "events": [
    {
      "path": "event:/SFX/Footstep",
      "bus": "bus:/SFX",
      "root": {
        "kind": "random",
        "avoidRepeat": 1,
        "volumeDb": [-3, 0],
        "pitchSemitones": [-1, 1],
        "children": [
          { "clip": "Audio/Clips/step_a.wav", "weight": 2 },
          { "clip": "Audio/Clips/step_b.wav" }
        ]
      },
      "concurrency": { "maxInstances": 4, "rule": "stopOldest" }
    },
    {
      "path": "event:/SFX/Engine",
      "loop": true,
      "root": { "clip": "Audio/Clips/engine.wav" },
      "modulations": [
        { "parameter": "rpm", "target": "pitchSemitones", "curve": [[0, -5], [1, 7]] }
      ],
      "attenuation": {
        "overrideSource": true,
        "rolloff": "linear",
        "minDistance": 2,
        "maxDistance": 40,
        "occlusion": 0.8
      }
    },
    {
      "path": "event:/Music/Combat",
      "bus": "bus:/Music",
      "stream": true,
      "loop": true,
      "bpm": 140,
      "beatsPerBar": 4,
      "root": { "clip": "Audio/Clips/combat.ogg" }
    }
  ]
}
```

**Nós** (`root.kind`), que se aninham livremente:

| `kind` | O que toca a cada disparo |
|---|---|
| `clip` | o arquivo (`startSec`/`endSec` recortam) |
| `random` | um filho, por `weight`, sem repetir os últimos `avoidRepeat` |
| `shuffle` | um filho, cada um uma vez antes de repetir |
| `sequence` | o próximo filho da lista |
| `layers` | todos juntos |
| `blend` | todos, com volume pelo valor de `parameter` (`blendMin`/`blendFadeIn`/`blendFadeOut`/`blendMax` em cada filho) |
| `switch` | o filho cujo `switchValue` é o valor arredondado de `parameter` |

`volumeDb`, `pitchSemitones` e `delaySec` são faixas `[min, max]` sorteadas em cada nó e somadas
descendo a árvore.

**Por evento:**

- `volume`, `pitch`, `loop`, `stream` (decodifica enquanto toca: música e ambientes longos),
  `bus`, `fadeInSec`, `fadeOutSec`.
- `sends`: `[{ "bus": "bus:/Reverb", "gainDb": -12 }]`.
- `modulations`: curva de um parâmetro sobre `volumeDb`, `pitchSemitones`, `lowPassHz`,
  `highPassHz` ou `sendDb`.
- `attenuation`: `rolloff` (`inverse`, `linear`, `exponential`, `custom` com `customCurve`),
  distâncias, `airAbsorption`, `occlusion`, `dopplerFactor` e cone
  (`coneInnerDegrees`, `coneOuterDegrees`, `coneOuterGain`). Sem `overrideSource`, as distâncias
  vêm do `AudioSourceComponent`.
- `concurrency`: `maxInstances`, `rule` (`stopOldest`, `stopQuietest`, `stopFarthest`,
  `rejectNew`), `cooldownSec`, `priority` (0 a 100, decide quem perde a voz).
- `retrigger`: `mode` (`pulse` mede de início a início; `offset`, do fim ao próximo início),
  `intervalSec`, `count` (0 = até parar), `scatterRadius`.

## Mixer

```json
{
  "version": 1,
  "maxVoices": 64,
  "buses": [
    { "path": "bus:/Master", "parent": "",
      "effects": [ { "kind": "limiter", "id": "limiter" } ] },
    { "path": "bus:/SFX" },
    { "path": "bus:/Voice" },
    { "path": "bus:/Music",
      "ducks": [ { "trigger": "bus:/Voice", "thresholdDb": -30, "amountDb": -9 } ] },
    { "path": "bus:/Reverb",
      "effects": [ { "kind": "reverb", "id": "reverb", "params": { "roomSize": 0.8 } } ] }
  ],
  "snapshots": [
    { "name": "Paused", "fadeSec": 0.3,
      "busVolumeDb": { "bus:/SFX": -60, "bus:/Music": -12 } }
  ],
  "parameters": [
    { "name": "rpm", "min": 0, "max": 1, "defaultValue": 0, "smoothingSec": 0.1 }
  ]
}
```

- **Buses**: `parent` (padrão `bus:/Master`), `volumeDb`, `muted`, `effects` (antes do fader),
  `sends` (depois do fader, no máximo 4) e `ducks`.
- **Efeitos**: `lowPass`, `highPass`, `bandPass`, `peakEq`, `lowShelf`, `highShelf`,
  `compressor`, `limiter`, `delay`, `reverb`, `distortion`. Cada um aceita `id`, `bypass`, `wet`
  (0 a 1) e `params`.
- **Snapshots**: só muda o que lista. Em `effectParams` a chave é `"bus|idDoEfeito|parametro"`
  (o parâmetro `wet` é a mistura do efeito).
- **Parâmetros**: valores que o jogo define e que `blend`, `switch` e `modulations` leem.

## API de gameplay

Injete `fg::AudioController` no construtor do sistema:

```cpp
#include <Frigga/Audio/AudioController.hpp>

class CarAudioSystem: public fr::System
{
  public:
    CarAudioSystem(const skr::Arc<fr::Registry> &registry,
                   const skr::Arc<fg::AudioController> &audio)
        : System(registry), mAudio(audio)
    {
    }

    void Start(fr::Entity car, const fra::Vec3 &muzzle)
    {
        // Som solto: chamadas se sobrepõem. O que não for dado vem do evento.
        mAudio->Play("event:/SFX/Gunshot", {.position = muzzle, .volume = 0.8f});

        // Preso a uma entidade: segue o Transform e para quando ela é destruída.
        mEngine = mAudio->PlayAttached("event:/SFX/Engine", car, {.fadeInSec = 0.3f});
    }

    void SetRpm(float rpm)
    {
        mEngine.SetParameter("rpm", rpm).SetVolume(0.9f);
    }

    void Shutdown()
    {
        mEngine.Stop(0.5f); // sem argumento, usa o fade-out do evento
    }

  private:
    skr::Arc<fg::AudioController> mAudio;
    fg::AudioVoice mEngine;
};
```

**Opções de `Play` e `PlayAttached`** (`fg::AudioPlayOptions`): `position` (torna o som 3D),
`volume` e `pitch` (multiplicam os do evento), `fadeInSec`, `loop`, `sync`, `parameters`,
`startSec`. Na inicialização designada, escreva na ordem em que os campos estão nesta lista.

**`fg::AudioVoice`** é copiável. Depois que o som acaba, ou vazia, todas as chamadas são
inofensivas. `IsValid()` diz se o som ainda existe (inclusive pausado ou em fade); `IsPlaying()`,
se não foi pausado nem parado.

**Threads.** Chamadas que mudam algo só enfileiram, então podem vir de `ForEachAsync`. O
`AudioSystem` aplica a fila na thread principal, no mesmo quadro (sons pedidos pela pipeline
`Render`, como marcadores de animação, entram no quadro seguinte). O som só toca em Play.

**Callbacks** rodam na thread principal e podem chamar o `AudioController`. A inscrição devolvida
precisa ser guardada: ao ser destruída, o callback é removido.

```cpp
fg::AudioSubscription beat = audio.OnBeat([](const fg::AudioBeat &b) { /* b.bar, b.beat */ });

const fg::AudioVoice line = audio.Play("event:/Voice/Intro");
fg::AudioSubscription done = audio.OnFinished(line, [] { /* próxima fala */ });
```

**Mix.** O que o jogo muda aqui é desfeito no Stop e mantido ao trocar de cena.

```cpp
audio.SetGlobalParameter("danger", 0.7f);
audio.ApplySnapshot("Paused");     // "" volta aos valores do mixer
audio.SetBusVolumeDb("bus:/Music", -6.0f, 0.5f);
audio.SetBusMute("bus:/SFX", true);
audio.SetBusPaused("bus:/SFX", false);
```

**Nomes gerados.** O botão **Code** do painel de bancos escreve `include/AudioEvents.hpp`:

```text
audio.Play(Audio::SFX::Gunshot);
audio.SetBusVolumeDb(Audio::Bus::Music, -6.0f);
```

### Fontes na cena

O `AudioSourceComponent` é o som próprio de uma entidade:

```cpp
audio.Play(radio);                            // recomeça a fonte
audio.Play(radio, "event:/Voice/News", true); // troca o evento; uma vez só
audio.Pause(radio);
audio.Resume(radio);
audio.Stop(radio);
audio.SetVolume(radio, 0.5f);
audio.SetParameter(radio, "rpm", 0.4f);
```

O `AudioListenerComponent` ativo é o ouvinte; sem nenhum, vale a câmera principal.

### Pausa, parada e troca de cena

- Pausar a simulação (ou `SetGamePaused`) pausa todos os sons, inclusive música, e eles retomam de
  onde estavam. Sons pedidos **durante** a pausa tocam, para menus; fontes de cena começam
  pausadas. O relógio musical continua correndo durante a pausa.
- Stop e a troca de cena param tudo. `OnFinished` não é chamado nesses dois casos.

### Marcadores de animação

Um marcador de clipe toca um som preso à entidade, sobrepondo os anteriores e sem alterar o
`AudioSourceComponent`. Vale a rota explícita do `AnimatorComponent`, depois
`footstepEventPath` para nomes com `Footstep`, depois o próprio nome, se for um evento existente.

## Zonas

**Create Audio Zone** na hierarquia, ou Add Component → Audio → Audio Zone. A forma (caixa ou
esfera) é centrada na entidade, gira com ela e acompanha a escala.

| Campo | Efeito enquanto o ouvinte está dentro |
|---|---|
| `blendDistance` | faixa em volta da forma onde a zona entra aos poucos |
| `priority` | a maior escolhe o snapshot e fica primeiro com o seu peso nos sends |
| `snapshot` | snapshot aplicado; ao sair volta o do jogo |
| `reverbBus`, `sendDb` | envia os sons 3D também para esse bus |
| `ambienceEvent` | evento 2D tocado dentro, com o volume da entrada; use um evento em loop |

Na faixa de `blendDistance` o snapshot já vale (a transição é o fade do snapshot); sends e
ambiente crescem com a distância.

## Música

```cpp
audio.PlayMusic("event:/Music/Explore");
audio.PlayMusic("event:/Music/Combat", {.fadeSec = 2.0f, .sync = fg::AudioSync::Bar});
audio.StopMusic(1.0f);
```

- Há uma música por vez; a nova faz crossfade com a anterior. Pedir a que já toca não a reinicia.
- O `bpm` do evento liga o relógio musical, usado por `sync` (`Beat` ou `Bar`), `OnBeat` e pelo
  `sync` de `Play`. Sem `bpm` não há relógio.
- Ao trocar em `Beat`/`Bar` para outro andamento, o relógio muda junto, com a precisão de um
  quadro.

## Oclusão e doppler

- Com `occlusion > 0` na atenuação, o `AudioSystem` lança raios do som ao ouvinte e abafa o que
  estiver atrás de um collider. Triggers, o corpo da própria fonte e o do ouvinte (ou o do pai
  mais próximo) não contam. Uma câmera em terceira pessoa que não seja filha do personagem tem o
  personagem como obstáculo: ponha o listener nele.
- O doppler vem do movimento entre quadros; saltos acima de 150 m/s são tratados como teleporte.

## Desempenho

- Limite repetições com `concurrency` (`maxInstances`, `cooldownSec`): tiros e passos em
  quantidade não precisam de todas as vozes.
- Acima de `maxVoices`, as vozes de menor prioridade ficam virtuais: mudas, mas avançando.
- Use `stream` em música e ambientes longos, e só neles.
- Oclusão custa um raio por som, com no máximo 8 raios por quadro em rodízio; ligue só onde se
  ouve diferença.
- Coloque efeitos no bus, não um bus por som.

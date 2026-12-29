# Plano: áudio (composição, mixagem, gameplay e editor)

Refatora o painel de áudio e o que está por baixo dele. As animações só entram no ponto em que
disparam som (`AnimationEventRouter`); os painéis de animação estão em outra branch.

## O que Unity, Unreal e FMOD fazem, e o que adotamos

| Recurso | Unity | Unreal | FMOD / Wwise | Frigga |
|---|---|---|---|---|
| Variação | Audio Random Container (Sequential, Shuffle, Random, Avoid Repeating) | Sound Cue, MetaSounds | Multi instrument | Árvore de nós no evento |
| Repetição automática | Pulse / Offset | nós de loop e delay | Scatterer | `AudioRetriggerDef`, com raio 3D |
| Reação ao gameplay | parâmetros expostos | Audio Modulation, parâmetros | RTPC, automação | parâmetros + curvas (`AudioModulationDef`) |
| Mixagem | Mixer, grupos, send/receive, ducking | Submixes e efeitos | buses, sends, sidechain | `AudioMixerDefinition` |
| Estados de mix | Snapshots | Sound Mixes, Control Buses | Snapshots | `AudioSnapshotDef` |
| Excesso de sons | prioridade, vozes virtuais | Sound Concurrency | stealing, virtual | `AudioConcurrencyDef` + vozes virtuais |
| Espaço | rolloff, reverb zones | Attenuation (absorção do ar, oclusão, foco) | spatializer | `AudioAttenuationDef`, zonas, oclusão por raycast |
| Música | `PlayScheduled` | Quartz | marcadores e quantização | relógio musical, `AudioSync` |
| Animação | Animation Events | Anim Notify "Play Sound" | - | marcadores do clip viram `Play` com parâmetros |
| Nomes no código | string | referência de asset | IDs gerados | `AudioEvents.hpp` gerado |

Fica de fora: síntese procedural em grafo (MetaSounds), HRTF, middleware externo. O miniaudio não
traz HRTF; exigiria Steam Audio.

## Problemas encontrados no código atual

1. O jogo publicado nunca chama `AssetRegistry::SetAudioEngine` nem carrega bancos
   (`src/Runtime/RuntimeApplication.cpp`): `event:/...` só funciona no Editor.
2. `StopEvent` inicia o fade e para o som na linha seguinte: o fade nunca é ouvido e há estalo.
3. Retomar uma pausa (`AudioSystem::syncSources` → `StartEvent`) volta ao início do som.
4. Um passo de animação numa entidade com `AudioSourceComponent` troca o `eventPath` da fonte.
5. `Play` numa fonte que já toca não faz nada; não há como sobrepor sons.
6. Ruídos, buses e volumes são por instância: não há hierarquia, efeitos, sends nem medidores.
   Mudanças no Mixer se perdem ao fechar o Editor e não chegam ao jogo.
7. O trim da Waveform não é salvo nem tocado. Doppler não recebe velocidade.
8. `PlayOneShotAt` fala direto com o motor, contra a regra "só o `AudioSystem` toca no backend".

## Arquitetura

```
gameplay ─ AudioController ─(fila, qualquer thread)→ AudioSystem ─→ IAudioEngine (MiniaudioEngine)
                                                                      ├ AudioEventEvaluator  (o que tocar)
                                                                      ├ vozes: ma_sound → VoiceNode (filtros, sends)
                                                                      └ BusNode por bus (efeitos → fader → ducking → medidor)
```

- `VoiceNode` e `BusNode` são `ma_node` próprios com 1 entrada e 1 + `kMaxAudioSends` saídas.
- O ducking lê o nível do bus gatilho por um atômico (um bloco de atraso), sem ciclo no grafo.
- A thread de áudio não aloca, não trava e não registra log. Parâmetros chegam por atômicos e são
  suavizados.
- `MiniaudioEngine` ganha um modo sem dispositivo (`ma_engine_config.noDevice`), com leitura de PCM,
  para os testes medirem o som de verdade.
- O avaliador e os efeitos não conhecem o miniaudio e têm testes próprios.

Os contratos estão nos headers: `AudioBankDefinition.hpp`, `AudioMixerDefinition.hpp`,
`AudioTypes.hpp`, `IAudioEngine.hpp`, e os internos `AudioEventEvaluator.hpp` e
`Dsp/AudioEffect.hpp`.

## API de gameplay

```cpp
// Som solto. Opções por nome; o que falta usa o valor do evento.
fg::AudioVoice shot = audio.Play(Audio::SFX::Gunshot, {.position = muzzle, .volume = 0.8f});

// Preso a uma entidade: segue o Transform e para com ela.
fg::AudioVoice engine = audio.PlayAttached(Audio::SFX::Engine, car, {.fadeInSec = 0.3f});
engine.SetParameter("rpm", rpm).SetVolume(0.9f); // encadeável
engine.Stop(0.5f);                               // fade
if(engine.IsPlaying()) { ... }

// Música: troca no próximo compasso, com crossfade.
audio.PlayMusic(Audio::Music::Combat, {.fadeSec = 2.0f, .sync = fg::AudioSync::Bar});
audio.OnBeat([](const fg::AudioBeat &beat) { ... }); // devolve uma inscrição RAII

// Mix.
audio.SetGlobalParameter("danger", 0.7f);
audio.ApplySnapshot("Paused");
audio.SetBusVolumeDb("bus:/Music", -6.0f, 0.5f);
```

- `AudioVoice` é uma alça copiável de 8 bytes mais um ponteiro. Depois que o som acaba, ou com uma
  alça vazia, todas as chamadas são inofensivas.
- `Play` pode ser chamado de `ForEachAsync`: só enfileira. O `AudioSystem` aplica no mesmo quadro.
- `Audio::SFX::Gunshot` vem do header gerado: `inline constexpr fg::AudioEventRef`, construída também
  a partir de string.
- `Play(entity, ...)`, `Stop(entity)` e os demais métodos por entidade continuam funcionando.

## Entregas

**Onda 1 (em paralelo, arquivos separados)**
- **1A Dados**: `AudioBankIO.cpp` v2 (lê v1), `AudioMixerIO.cpp`, `AudioMixerDefinition.cpp`,
  `AudioEventEvaluator.cpp`, versões em `FormatVersions.hpp`.
- **1B DSP**: `src/Frigga/Audio/Dsp/*` — todos os `AudioEffectKind`.
- **1C Motor**: `MiniaudioEngine`, `VoiceNode`, `BusNode`, vozes virtuais, snapshots, relógio.

**Onda 2**
- **2 Gameplay**: `AudioController`, `AudioVoice`, `AudioSystem`, `AudioZoneComponent`, oclusão,
  doppler, serialização (cena 19), `AnimationEventRouter`, bancos e mixer no jogo publicado e no cook.

**Onda 3 (em paralelo)**
- **3A Mixer**: strips com medidores, efeitos, sends, ducking, snapshots, parâmetros, painel de vozes.
- **3B Eventos**: lista e árvore do evento, curvas, atenuação, teste com parâmetros, waveform com
  trim e playhead, inspector da fonte, layout do workflow, gerador de `AudioEvents.hpp`.

**Revisão final**: suíte completa, documentação de uso em `docs/audio.md`, `CLAUDE.md`.

## Regras de compatibilidade
- Bancos v1 e cenas atuais abrem sem mudança e soam igual, salvo os problemas listados acima.
- Um projeto sem `mixer.audiomixer.json` usa `DefaultAudioMixer()`; nada é gravado até salvar.
- A ABI do SDK sobe para 25 nos três lugares que o `AGENTS.md` lista; a cena vai a 19. A branch das
  animações usa 26 e 20: quem fizer merge depois fica com o número maior.

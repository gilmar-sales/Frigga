#pragma once

#include "Frigga/Audio/IAudioEngine.hpp"

#include <Frigga/Core/Layer.hpp>

#include <Skirnir/Skirnir.hpp>

#include <array>

/// What the engine is playing right now: voice counts, DSP load and one row per voice.
class AudioVoicesLayer: public fg::Layer
{
  public:
    explicit AudioVoicesLayer(skr::Arc<fg::IAudioEngine> audioEngine);
    ~AudioVoicesLayer() override = default;

    void onGui() override;

  private:
    skr::Arc<fg::IAudioEngine> mAudioEngine;
    std::array<char, 128>      mFilter {};
};

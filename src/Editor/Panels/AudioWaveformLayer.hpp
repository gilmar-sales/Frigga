#pragma once

#include "Editor/Ui/AudioEditorSession.hpp"

#include <Frigga/Core/Layer.hpp>

#include <string>

/// Waveform of the selected clip node, with its trim handles and the audition playhead.
class AudioWaveformLayer: public fg::Layer
{
  public:
    explicit AudioWaveformLayer(skr::Arc<AudioEditorSession> session);
    ~AudioWaveformLayer() override = default;

    void onGui() override;

  private:
    void draw(const fg::WaveformData &data, const std::string &clip, fg::AudioNodeDef *node);

    skr::Arc<AudioEditorSession> mSession;
    std::string mClip; ///< The view belongs to it.
    float mViewStart  = 0.0f;
    float mViewLength = 0.0f; ///< 0 shows everything.
};

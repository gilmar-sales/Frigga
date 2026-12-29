#pragma once

#include "Editor/Ui/AudioEditorSession.hpp"

#include <Frigga/Core/Layer.hpp>

/// Transport of the selected event, its parameters and, for 3D sounds, where it comes from.
class AudioAuditionLayer: public fg::Layer
{
  public:
    explicit AudioAuditionLayer(skr::Arc<AudioEditorSession> session);
    ~AudioAuditionLayer() override = default;

    void onGui() override;

  private:
    /// True while the source is being dragged.
    bool drawPad(const fg::AudioBankEventDef &event);

    skr::Arc<AudioEditorSession> mSession;
    /// Event the 3D toggle was last defaulted for.
    std::string mEventPath;
};

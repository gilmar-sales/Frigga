#pragma once

#include "Editor/Ui/AudioEditorSession.hpp"

#include <Frigga/Core/Layer.hpp>

/// Editor of the selected event: what it plays and how. A one-clip event shows little more
/// than its clip; everything else sits in closed sections.
class AudioEventLayer: public fg::Layer
{
  public:
    explicit AudioEventLayer(skr::Arc<AudioEditorSession> session);
    ~AudioEventLayer() override = default;

    void onGui() override;

  private:
    void drawFix(const editoraudio::EventWarning &warning);
    void drawBasics(fg::AudioBankEventDef &event);
    void drawComposition(fg::AudioBankEventDef &event);
    void drawTree(const fg::AudioNodeDef &node, const editoraudio::NodePath &path);
    void drawNodeMenu(const editoraudio::NodePath &path);
    void drawNode(fg::AudioNodeDef &node, const fg::AudioNodeDef *parent);
    void drawBlendAxis(fg::AudioNodeDef &blend);
    void drawRouting(fg::AudioBankEventDef &event);
    void drawModulations(fg::AudioBankEventDef &event);
    void drawAttenuation(fg::AudioBankEventDef &event);
    void drawPlayback(fg::AudioBankEventDef &event);

    /// Changes the selected event's tree before the next frame.
    void edit(std::function<void(fg::AudioNodeDef &root, editoraudio::NodePath &selected)> action);
    void acceptDrop(const editoraudio::NodePath &path, bool container);
    [[nodiscard]] std::pair<float, float> parameterRange(const std::string &name) const;

    skr::Arc<AudioEditorSession> mSession;
};

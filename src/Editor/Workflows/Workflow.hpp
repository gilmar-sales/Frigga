#pragma once

#include <Frigga/Core/Layer.hpp>
#include <Frigga/Core/LayerStack.hpp>

#include <imgui.h>

class Workflow: public fg::Layer
{
  public:
    Workflow(std::string name): fg::Layer(name) {}
    Workflow(std::string name, std::vector<skr::Arc<fg::Layer>> layers = {});

    ~Workflow() = default;

    void onGuiBegin() override;
    void onGuiEnd() override;
    void onUpdate() override;
    void onSuspend() override;
    void onEvent(fg::Event &event) override;

    // Builds a default dock tree for this workflow into the given dockspace.
    // Called when the dockspace has no saved layout, or on Reset Layout.
    virtual void buildDefaultDockLayout(ImGuiID dockspaceId);
    /// Part of the dockspace id: changing it discards the saved layout of this workflow only.
    [[nodiscard]] virtual const char *LayoutVersion() const
    {
        return "v2";
    }
    /// Whether the user can stay in this workflow while the game runs. It must then host a
    /// GameplayLayer, which owns the game's viewport and input.
    [[nodiscard]] virtual bool AvailableDuringPlay() const
    {
        return false;
    }

  private:
    fg::LayerStack m_layerStack;
};

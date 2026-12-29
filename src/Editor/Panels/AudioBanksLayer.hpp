#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/Ui/AudioEditorSession.hpp"

#include <Freya/Core/Window.hpp>
#include <Frigga/Core/Layer.hpp>

#include <set>
#include <string>
#include <vector>

/// Browser of the events of every bank, grouped by the folders of their paths, and of the
/// audio clips new events are made from.
class AudioBanksLayer: public fg::Layer
{
  public:
    AudioBanksLayer(skr::Arc<AudioEditorSession> session, skr::Arc<fra::Window> window);
    ~AudioBanksLayer() override = default;

    void onGui() override;
    void onUpdate() override;

  private:
    struct Leaf
    {
        std::string bank;
        int event = 0;
    };
    struct Folder
    {
        std::map<std::string, Folder> folders;
        std::vector<std::pair<std::string, Leaf>> events;
    };

    void drawToolbar();
    void drawEvents();
    void drawFolder(const Folder &folder, const std::string &path);
    void drawEvent(const std::string &name, const Leaf &leaf);
    void drawClips();
    void drawPopups();
    void acceptClipDrop();
    /// Takes an event dragged onto the last item into @p folder.
    void acceptEventDrop(const std::string &folder);
    void createFromClips(std::vector<std::string> clips);
    void beginRename(const Leaf &leaf);
    void importFile(bool bank);

    skr::Arc<AudioEditorSession> mSession;
    skr::Arc<fra::Window> mWindow;
    EditorFileDialog mFileDialog;

    std::string mSearch;
    std::string mClipSearch;
    std::string mNewBankName;
    std::set<std::string> mClipSelection;
    std::string mClipAnchor;
    std::vector<std::string> mDroppedClips; ///< Waiting for Random / Shuffle / Layers.
    Leaf mRenaming;
    std::string mRenameText;
    bool mOpenDropPopup   = false;
    bool mOpenRenamePopup = false;
};

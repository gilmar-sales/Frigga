#include "AudioBanksLayer.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/AudioWidgets.hpp"
#include "Frigga/Asset/AssetRegistry.hpp"

#include <algorithm>
#include <sstream>

namespace
{
    const fra::FileDialogFilter kBankFilters[] = {
        {"Audio Banks", "audiobank.json;json"},
        {"All files",   "*"                  },
    };
    const fra::FileDialogFilter kClipFilters[] = {
        {"Audio",     "wav;ogg;mp3;flac"},
        {"All files", "*"               },
    };

    std::vector<std::string> Lines(const char *text)
    {
        std::vector<std::string> lines;
        std::istringstream stream(text);
        for(std::string line; std::getline(stream, line);)
        {
            lines.push_back(line);
        }
        return lines;
    }
} // namespace

AudioBanksLayer::AudioBanksLayer(skr::Arc<AudioEditorSession> session, skr::Arc<fra::Window> window)
    : Layer("Audio Banks"), mSession(std::move(session)), mWindow(std::move(window))
{
}

void AudioBanksLayer::onUpdate()
{
    mFileDialog.Poll(mSession->Assets().CatalogGeneration());
}

void AudioBanksLayer::onGui()
{
    if(!ImGui::Begin(EditorDock::WindowId(getName().c_str()).c_str()))
    {
        ImGui::End();
        return;
    }
    mSession->HandleShortcuts();
    drawToolbar();

    if(ImGui::BeginTabBar("##browser"))
    {
        if(ImGui::BeginTabItem("Events"))
        {
            drawEvents();
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Clips"))
        {
            drawClips();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    drawPopups();
    ImGui::End();
}

void AudioBanksLayer::importFile(bool bank)
{
    const auto callback = [](void *userdata, const std::filesystem::path &path) {
        auto *self = static_cast<AudioBanksLayer *>(userdata);
        if(path.empty() || !self->mSession->Editable())
        {
            return;
        }
        auto &assets  = self->mSession->Assets();
        const bool ok = fg::AssetRegistry::IsBankFilename(path.filename().string())
                            ? assets.ImportBank(path).has_value()
                            : assets.ImportAudioClip(path).has_value();
        self->mSession->status =
            (ok ? "Imported " : "Could not import ") + path.filename().string();
    };
    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(),
                     bank ? std::span(kBankFilters) : std::span(kClipFilters), {},
                     mSession->Assets().CatalogGeneration(), callback, this);
}

void AudioBanksLayer::drawToolbar()
{
    auto &document = mSession->document;
    // Buttons wrap when the panel is narrow.
    const auto sameLine = [](const char *label) {
        const auto &style = ImGui::GetStyle();
        const float width =
            ImGui::CalcTextSize(label, nullptr, true).x + 2.0f * style.FramePadding.x;
        const float right = ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x;
        if(ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right)
        {
            ImGui::SameLine();
        }
    };
    ImGui::BeginDisabled(!mSession->Editable());
    if(ImGui::Button("New Event"))
    {
        mSession->Defer(
            [session = mSession] { session->CreateEvent({}, fg::AudioNodeKind::Random); });
    }
    EditorAudioUi::Help("An event is a named sound that gameplay code and components play.");
    sameLine("Bank...");
    if(ImGui::Button("Bank..."))
    {
        ImGui::OpenPopup("##bankMenu");
    }
    EditorAudioUi::Help("A bank is a file that holds events.");
    if(ImGui::BeginPopup("##bankMenu"))
    {
        ImGui::SetNextItemWidth(Carbon::Px(200.0f));
        EditorAudioUi::InputText("##newBank", mNewBankName, "New bank name...");
        ImGui::SameLine();
        if(ImGui::Button("Create"))
        {
            mSession->Defer(
                [session = mSession, name = mNewBankName] { session->CreateBank(name); });
            mNewBankName.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::BeginDisabled(mFileDialog.Busy());
        if(ImGui::MenuItem("Import bank..."))
        {
            importFile(true);
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    const auto selected = document.selection.bank;
    sameLine(ICON_FG_SAVE " Save");
    ImGui::BeginDisabled(!document.AnyDirty());
    if(ImGui::Button(ICON_FG_SAVE " Save"))
    {
        mSession->Defer([session = mSession] { session->SaveAll(); });
    }
    EditorAudioUi::Help("Saves every changed bank.");
    ImGui::EndDisabled();
    sameLine("Revert");
    ImGui::BeginDisabled(!document.Dirty(selected));
    if(ImGui::Button("Revert"))
    {
        mSession->Defer([session = mSession, selected] { session->Revert(selected); });
    }
    EditorAudioUi::Help("Goes back to the saved version of the selected event's bank.");
    ImGui::EndDisabled();
    sameLine(ICON_FG_CODE " Code");
    if(ImGui::Button(ICON_FG_CODE " Code"))
    {
        mSession->status = "include/AudioEvents.hpp is up to date.";
        mSession->GenerateCode();
    }
    EditorAudioUi::Help("Writes include/AudioEvents.hpp with the names of events, buses, "
                        "parameters and snapshots. Saving also does it.");
    ImGui::EndDisabled();

    for(const auto &view: document.Banks())
    {
        if(document.Dirty(view.path))
        {
            ImGui::TextColored(Carbon::Color().supportWarning, "Unsaved: %.*s",
                               static_cast<int>(view.path.size()), view.path.data());
        }
    }
    if(!mSession->status.empty())
    {
        ImGui::PushTextWrapPos();
        ImGui::TextDisabled("%s", mSession->status.c_str());
        ImGui::PopTextWrapPos();
    }
}

void AudioBanksLayer::drawEvents()
{
    ImGui::SetNextItemWidth(-1.0f);
    EditorAudioUi::InputText("##search", mSearch, "Search events...");

    Folder root;
    const auto banks = mSession->document.Banks();
    for(const auto &view: banks)
    {
        for(int i = 0; i < static_cast<int>(view.bank->events.size()); ++i)
        {
            const auto &path = view.bank->events[static_cast<std::size_t>(i)].path;
            if(!EditorAudioUi::Matches(path, mSearch))
            {
                continue;
            }
            std::string_view rest = path;
            if(rest.starts_with("event:/"))
            {
                rest.remove_prefix(7);
            }
            Folder *folder = &root;
            for(auto slash = rest.find('/'); slash != std::string_view::npos;
                slash      = rest.find('/'))
            {
                folder = &folder->folders[std::string(rest.substr(0, slash))];
                rest.remove_prefix(slash + 1);
            }
            folder->events.emplace_back(rest.empty() ? "(unnamed)" : std::string(rest),
                                        Leaf{std::string(view.path), i});
        }
    }

    if(ImGui::BeginChild("##events"))
    {
        drawFolder(root, {});
        if(banks.empty())
        {
            ImGui::TextWrapped("No banks yet. Create an event, or drop audio clips here.");
        }
        // The rest of the list takes clips, and events going to the top level.
        const auto space = ImGui::GetContentRegionAvail();
        ImGui::Dummy({space.x, std::max(space.y, Carbon::Px(48.0f))});
        acceptClipDrop();
        acceptEventDrop({});
    }
    ImGui::EndChild();
}

void AudioBanksLayer::acceptClipDrop()
{
    if(!mSession->Editable() || !ImGui::BeginDragDropTarget())
    {
        return;
    }
    if(const auto *payload = ImGui::AcceptDragDropPayload(EditorAudioUi::kClipsDragId))
    {
        createFromClips(Lines(static_cast<const char *>(payload->Data)));
    }
    if(const auto *payload = ImGui::AcceptDragDropPayload(kAssetDragPayloadId))
    {
        const auto handle  = *static_cast<const AssetDragPayload *>(payload->Data);
        const auto *record = mSession->Library().Database().Resolve(handle);
        if(record && record->type == editorassets::AssetType::AudioClip)
        {
            createFromClips({record->path});
        }
    }
    ImGui::EndDragDropTarget();
}

void AudioBanksLayer::acceptEventDrop(const std::string &folder)
{
    if(!mSession->Editable() || !ImGui::BeginDragDropTarget())
    {
        return;
    }
    if(const auto *payload = ImGui::AcceptDragDropPayload(EditorAudioUi::kEventDragId))
    {
        const std::string event = static_cast<const char *>(payload->Data);
        mSession->Defer([session = mSession, event, folder] {
            session->document.ReparentEvent(event, folder);
        });
    }
    ImGui::EndDragDropTarget();
}

void AudioBanksLayer::createFromClips(std::vector<std::string> clips)
{
    if(clips.size() > 1)
    {
        mDroppedClips  = std::move(clips);
        mOpenDropPopup = true;
        return;
    }
    mSession->Defer([session = mSession, clips = std::move(clips)] {
        session->CreateEvent(clips, fg::AudioNodeKind::Random);
    });
}

void AudioBanksLayer::drawFolder(const Folder &folder, const std::string &path)
{
    for(const auto &[name, child]: folder.folders)
    {
        if(!mSearch.empty())
        {
            ImGui::SetNextItemOpen(true);
        }
        const auto label     = std::string(ICON_FG_FOLDER " ") + name + "###" + name;
        const auto childPath = path.empty() ? name : path + "/" + name;
        const bool open = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen |
                                                               ImGuiTreeNodeFlags_SpanAvailWidth);
        acceptEventDrop(childPath);
        if(open)
        {
            drawFolder(child, childPath);
            ImGui::TreePop();
        }
    }
    for(const auto &[name, leaf]: folder.events)
    {
        drawEvent(name, leaf);
    }
}

void AudioBanksLayer::drawEvent(const std::string &name, const Leaf &leaf)
{
    auto &document   = mSession->document;
    const auto *bank = document.Working(leaf.bank);
    const auto &path = bank->events[static_cast<std::size_t>(leaf.event)].path;

    std::string problems;
    for(const auto &warning: mSession->Warnings())
    {
        if(warning.bank == leaf.bank && warning.event == leaf.event)
        {
            problems += "\n" + warning.message;
        }
    }

    ImGui::PushID(leaf.bank.c_str());
    ImGui::PushID(leaf.event);
    const bool selected =
        document.selection.bank == leaf.bank && document.selection.event == leaf.event;
    const auto label =
        std::string(problems.empty() ? ICON_FG_VOLUME_UP : ICON_FG_CLOSE_CIRCLE) + " " + name;
    if(!problems.empty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().supportWarning);
    }
    // A tree leaf, so its label lines up with the folders beside it.
    ImGui::TreeNodeEx("##event",
                      ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen |
                          ImGuiTreeNodeFlags_SpanAvailWidth |
                          (selected ? ImGuiTreeNodeFlags_Selected : 0),
                      "%s", label.c_str());
    const bool clicked = ImGui::IsItemClicked();
    if(!problems.empty())
    {
        ImGui::PopStyleColor();
    }
    if(clicked)
    {
        if(!selected)
        {
            document.Select(leaf.bank, leaf.event);
        }
        mSession->browsedClip.clear();
        if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            mSession->Play();
        }
    }
    ImGui::SetItemTooltip("%s\n%s%s", path.c_str(), leaf.bank.c_str(), problems.c_str());
    if(ImGui::BeginDragDropSource())
    {
        ImGui::SetDragDropPayload(EditorAudioUi::kEventDragId, path.c_str(), path.size() + 1);
        ImGui::TextUnformatted(path.c_str());
        ImGui::EndDragDropSource();
    }

    const bool editable = mSession->Editable();
    const bool keys =
        selected && editable && ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput;
    bool remove = keys && ImGui::IsKeyPressed(ImGuiKey_Delete, false);
    if(keys && ImGui::IsKeyPressed(ImGuiKey_F2, false))
    {
        beginRename(leaf);
    }

    if(ImGui::BeginPopupContextItem())
    {
        if(ImGui::MenuItem("Play"))
        {
            document.Select(leaf.bank, leaf.event);
            mSession->browsedClip.clear();
            mSession->Play();
        }
        ImGui::BeginDisabled(!editable);
        if(ImGui::MenuItem("Assign to selected entity"))
        {
            mSession->Defer([session = mSession, path] { session->AssignToSelectedEntity(path); });
        }
        ImGui::Separator();
        if(ImGui::MenuItem("Rename...", "F2"))
        {
            beginRename(leaf);
        }
        if(ImGui::MenuItem("Duplicate"))
        {
            mSession->Defer([session = mSession, leaf] {
                session->document.DuplicateEvent(leaf.bank, leaf.event);
            });
        }
        if(ImGui::BeginMenu("Move to bank"))
        {
            for(const auto &view: document.Banks())
            {
                const std::string target(view.path);
                if(target != leaf.bank && ImGui::MenuItem(target.c_str()))
                {
                    mSession->Defer([session = mSession, leaf, target] {
                        session->document.MoveEvent(leaf.bank, leaf.event, target);
                    });
                }
            }
            ImGui::EndMenu();
        }
        remove |= ImGui::MenuItem("Delete", "Del");
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    if(remove)
    {
        mSession->Defer([session = mSession, leaf] {
            session->Stop();
            session->document.RemoveEvent(leaf.bank, leaf.event);
        });
    }
    ImGui::PopID();
    ImGui::PopID();
}

void AudioBanksLayer::beginRename(const Leaf &leaf)
{
    mRenaming = leaf;
    mRenameText =
        mSession->document.Working(leaf.bank)->events[static_cast<std::size_t>(leaf.event)].path;
    mOpenRenamePopup = true;
}

void AudioBanksLayer::drawClips()
{
    ImGui::SetNextItemWidth(-1.0f);
    EditorAudioUi::InputText("##clipSearch", mClipSearch, "Search clips...");
    const bool editable = mSession->Editable();
    ImGui::BeginDisabled(!editable || mFileDialog.Busy());
    if(ImGui::Button("Import..."))
    {
        importFile(false);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!editable || mClipSelection.empty());
    if(ImGui::Button("New Event From Selection"))
    {
        createFromClips({mClipSelection.begin(), mClipSelection.end()});
    }
    ImGui::EndDisabled();

    if(ImGui::BeginChild("##clips"))
    {
        std::vector<std::string> shown;
        for(auto &clip: mSession->ClipPaths())
        {
            if(EditorAudioUi::Matches(clip, mClipSearch))
            {
                shown.push_back(std::move(clip));
            }
        }
        for(const auto &clip: shown)
        {
            if(ImGui::Selectable(clip.c_str(), mClipSelection.contains(clip),
                                 ImGuiSelectableFlags_AllowDoubleClick))
            {
                const auto &io    = ImGui::GetIO();
                const auto anchor = std::ranges::find(shown, mClipAnchor);
                if(io.KeyShift && anchor != shown.end())
                {
                    const auto here = std::ranges::find(shown, clip);
                    mClipSelection.insert(std::min(anchor, here), std::max(anchor, here) + 1);
                }
                else
                {
                    if(!io.KeyCtrl)
                    {
                        mClipSelection.clear();
                    }
                    if(io.KeyCtrl && mClipSelection.contains(clip))
                    {
                        mClipSelection.erase(clip);
                    }
                    else
                    {
                        mClipSelection.insert(clip);
                    }
                    mClipAnchor = clip;
                }
                mSession->browsedClip = clip;
                if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                {
                    mSession->PlayClip(clip);
                }
            }
            if(ImGui::BeginDragDropSource())
            {
                std::string payload;
                if(mClipSelection.contains(clip))
                {
                    for(const auto &selected: mClipSelection)
                    {
                        payload += selected + "\n";
                    }
                }
                else
                {
                    payload = clip + "\n";
                }
                ImGui::SetDragDropPayload(EditorAudioUi::kClipsDragId, payload.c_str(),
                                          payload.size() + 1);
                ImGui::TextUnformatted(payload.c_str());
                ImGui::EndDragDropSource();
            }
        }
        if(shown.empty())
        {
            ImGui::TextDisabled("No audio clips in Resources.");
        }
    }
    ImGui::EndChild();
}

void AudioBanksLayer::drawPopups()
{
    if(std::exchange(mOpenDropPopup, false))
    {
        ImGui::OpenPopup("##newFromClips");
    }
    if(ImGui::BeginPopup("##newFromClips"))
    {
        ImGui::Text("One event from %d clips:", static_cast<int>(mDroppedClips.size()));
        const auto choose = [this](const char *label, const char *help, fg::AudioNodeKind kind) {
            if(ImGui::MenuItem(label))
            {
                mSession->Defer([session = mSession, clips = mDroppedClips, kind] {
                    session->CreateEvent(clips, kind);
                });
            }
            EditorAudioUi::Help(help);
        };
        choose("Random", "Each play picks one of them.", fg::AudioNodeKind::Random);
        choose("Shuffle", "Each play picks one; all are heard before any repeats.",
               fg::AudioNodeKind::Shuffle);
        choose("Layers", "Each play starts all of them together.", fg::AudioNodeKind::Layers);
        ImGui::EndPopup();
    }

    if(std::exchange(mOpenRenamePopup, false))
    {
        ImGui::OpenPopup("Rename event");
    }
    if(ImGui::BeginPopupModal("Rename event", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("Path ('/' makes folders). Sources and code that use the old "
                               "path are not updated.");
        if(ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(Carbon::Px(360.0f));
        EditorAudioUi::InputText("##path", mRenameText);
        const bool accept = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
        if(Carbon::Button("Rename", Carbon::ButtonKind::Primary) || accept)
        {
            mSession->Defer([session = mSession, leaf = mRenaming, path = mRenameText] {
                auto *bank = session->document.Working(leaf.bank);
                if(bank && leaf.event < static_cast<int>(bank->events.size()))
                {
                    bank->events[static_cast<std::size_t>(leaf.event)].path = path;
                }
            });
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if(Carbon::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

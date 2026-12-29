#include "AudioDocument.hpp"

#include <algorithm>

namespace editoraudio
{
    AudioDocument::Bank *AudioDocument::find(std::string_view path)
    {
        const auto it = std::ranges::find(mBanks, path, &Bank::path);
        return it == mBanks.end() ? nullptr : &*it;
    }

    const AudioDocument::Bank *AudioDocument::find(std::string_view path) const
    {
        const auto it = std::ranges::find(mBanks, path, &Bank::path);
        return it == mBanks.end() ? nullptr : &*it;
    }

    void AudioDocument::clearHistory()
    {
        mUndo.clear();
        mRedo.clear();
    }

    void AudioDocument::Load(std::string_view path, const fg::AudioBankDefinition &onDisk)
    {
        if(auto *bank = find(path))
        {
            if(bank->saved == onDisk)
            {
                return;
            }
            const bool dirty = bank->working != bank->saved;
            bank->saved      = onDisk;
            if(!dirty)
            {
                bank->working   = onDisk;
                bank->committed = onDisk;
                clearHistory();
            }
            return;
        }
        const auto at = std::ranges::lower_bound(mBanks, path, {}, &Bank::path);
        mBanks.insert(at, Bank{std::string(path), onDisk, onDisk, onDisk});
    }

    void AudioDocument::Drop(std::string_view path)
    {
        if(std::erase_if(mBanks, [path](const Bank &bank) { return bank.path == path; }) == 0)
        {
            return;
        }
        clearHistory();
        if(selection.bank == path)
        {
            selection = {};
        }
    }

    void AudioDocument::Clear()
    {
        mBanks.clear();
        clearHistory();
        selection           = {};
        mCommittedSelection = {};
    }

    std::vector<BankView> AudioDocument::Banks() const
    {
        std::vector<BankView> views;
        views.reserve(mBanks.size());
        for(const auto &bank: mBanks)
        {
            views.push_back({bank.path, &bank.working});
        }
        return views;
    }

    fg::AudioBankDefinition *AudioDocument::Working(std::string_view path)
    {
        auto *bank = find(path);
        return bank ? &bank->working : nullptr;
    }

    const fg::AudioBankDefinition *AudioDocument::Saved(std::string_view path) const
    {
        const auto *bank = find(path);
        return bank ? &bank->saved : nullptr;
    }

    bool AudioDocument::Dirty(std::string_view path) const
    {
        const auto *bank = find(path);
        return bank && bank->working != bank->saved;
    }

    bool AudioDocument::AnyDirty() const
    {
        return std::ranges::any_of(mBanks,
                                   [](const Bank &bank) { return bank.working != bank.saved; });
    }

    fg::AudioBankEventDef *AudioDocument::SelectedEvent()
    {
        auto *bank = find(selection.bank);
        if(!bank || selection.event < 0 ||
           selection.event >= static_cast<int>(bank->working.events.size()))
        {
            return nullptr;
        }
        return &bank->working.events[static_cast<std::size_t>(selection.event)];
    }

    void AudioDocument::Select(std::string bank, int event)
    {
        selection = {std::move(bank), event, {}};
    }

    bool AudioDocument::Select(std::string_view eventPath)
    {
        for(const auto &bank: mBanks)
        {
            const auto &events = bank.working.events;
            const auto it      = std::ranges::find(events, eventPath, &fg::AudioBankEventDef::path);
            if(it != events.end())
            {
                Select(bank.path, static_cast<int>(it - events.begin()));
                return true;
            }
        }
        return false;
    }

    bool AudioDocument::Commit()
    {
        Step step{.changes = {}, .before = mCommittedSelection, .after = selection};
        for(auto &bank: mBanks)
        {
            if(bank.working != bank.committed)
            {
                step.changes.push_back({bank.path, std::move(bank.committed), bank.working});
                bank.committed = bank.working;
            }
        }
        mCommittedSelection = selection;
        if(step.changes.empty())
        {
            return false;
        }
        mUndo.push_back(std::move(step));
        if(mUndo.size() > kHistoryCapacity)
        {
            mUndo.pop_front();
        }
        mRedo.clear();
        return true;
    }

    bool AudioDocument::apply(std::deque<Step> &from, std::deque<Step> &to, bool undo)
    {
        if(from.empty())
        {
            return false;
        }
        Step step = std::move(from.back());
        from.pop_back();
        for(const auto &change: step.changes)
        {
            if(auto *bank = find(change.bank))
            {
                bank->working   = undo ? change.before : change.after;
                bank->committed = bank->working;
            }
        }
        selection           = undo ? step.before : step.after;
        mCommittedSelection = selection;
        to.push_back(std::move(step));
        return true;
    }

    bool AudioDocument::Undo()
    {
        Commit();
        return apply(mUndo, mRedo, true);
    }

    bool AudioDocument::Redo()
    {
        Commit();
        return apply(mRedo, mUndo, false);
    }

    void AudioDocument::MarkSaved(std::string_view path, const fg::AudioBankDefinition &onDisk)
    {
        Commit();
        if(auto *bank = find(path))
        {
            bank->working   = onDisk;
            bank->saved     = onDisk;
            bank->committed = onDisk;
        }
    }

    void AudioDocument::Revert(std::string_view path)
    {
        Commit();
        if(auto *bank = find(path))
        {
            bank->working = bank->saved;
            Commit();
        }
    }

    void AudioDocument::AddEvent(std::string_view path, fg::AudioBankEventDef event)
    {
        if(auto *bank = find(path))
        {
            bank->working.events.push_back(std::move(event));
            Select(bank->path, static_cast<int>(bank->working.events.size()) - 1);
        }
    }

    void AudioDocument::RemoveEvent(std::string_view path, int index)
    {
        auto *bank = find(path);
        if(!bank || index < 0 || index >= static_cast<int>(bank->working.events.size()))
        {
            return;
        }
        bank->working.events.erase(bank->working.events.begin() + index);
        if(selection.bank == path)
        {
            if(selection.event == index)
            {
                selection.event = -1;
                selection.node.clear();
            }
            else if(selection.event > index)
            {
                --selection.event;
            }
        }
    }

    void AudioDocument::DuplicateEvent(std::string_view path, int index)
    {
        auto *bank = find(path);
        if(!bank || index < 0 || index >= static_cast<int>(bank->working.events.size()))
        {
            return;
        }
        auto copy        = bank->working.events[static_cast<std::size_t>(index)];
        const auto views = Banks();
        copy.path        = UniqueEventPath(views, copy.path);
        bank->working.events.insert(bank->working.events.begin() + index + 1, std::move(copy));
        Select(bank->path, index + 1);
    }

    void AudioDocument::ReparentEvent(std::string_view path, std::string_view folder)
    {
        if(!Select(path))
        {
            return;
        }
        std::string wanted = "event:/";
        if(!folder.empty())
        {
            wanted.append(folder).append("/");
        }
        // npos + 1 is 0, so a path without folders is all name.
        wanted.append(path.substr(path.rfind('/') + 1));
        auto *event = SelectedEvent();
        if(event->path != wanted)
        {
            const auto views = Banks();
            event->path      = UniqueEventPath(views, wanted);
        }
    }

    void AudioDocument::MoveEvent(std::string_view from, int index, std::string_view to)
    {
        auto *source = find(from);
        auto *target = find(to);
        if(!source || !target || source == target || index < 0 ||
           index >= static_cast<int>(source->working.events.size()))
        {
            return;
        }
        auto event = std::move(source->working.events[static_cast<std::size_t>(index)]);
        source->working.events.erase(source->working.events.begin() + index);
        target->working.events.push_back(std::move(event));
        Select(target->path, static_cast<int>(target->working.events.size()) - 1);
    }
} // namespace editoraudio

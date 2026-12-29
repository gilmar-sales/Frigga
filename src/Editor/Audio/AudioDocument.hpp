#pragma once

#include "AudioEventEdit.hpp"

#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace editoraudio
{
    struct Selection
    {
        std::string bank;
        int event = -1;
        NodePath node;

        bool operator==(const Selection &) const = default;
    };

    /// The banks being edited, with their unsaved changes and undo history. Widgets change the
    /// working definitions directly; Commit, called between gestures, turns whatever changed
    /// into one undo step.
    class AudioDocument
    {
      public:
        static constexpr std::size_t kHistoryCapacity = 128;

        Selection selection;

        /// Takes a bank as read from disk. A bank with unsaved changes keeps them. A disk
        /// version that differs from the last one seen drops the history, which predates it.
        void Load(std::string_view path, const fg::AudioBankDefinition &onDisk);
        /// Forgets a bank that no longer exists, with its history.
        void Drop(std::string_view path);
        void Clear();

        [[nodiscard]] std::vector<BankView> Banks() const;
        [[nodiscard]] fg::AudioBankDefinition *Working(std::string_view path);
        [[nodiscard]] const fg::AudioBankDefinition *Saved(std::string_view path) const;
        [[nodiscard]] bool Dirty(std::string_view path) const;
        [[nodiscard]] bool AnyDirty() const;

        [[nodiscard]] fg::AudioBankEventDef *SelectedEvent();
        /// Selects an event by path, in any bank. False when none has it.
        bool Select(std::string_view eventPath);
        void Select(std::string bank, int event);

        /// Records everything changed since the last call as one step. False when nothing did.
        bool Commit();
        bool Undo();
        bool Redo();
        [[nodiscard]] bool CanUndo() const
        {
            return !mUndo.empty();
        }
        [[nodiscard]] bool CanRedo() const
        {
            return !mRedo.empty();
        }

        /// The working definition is now @p onDisk (as the file reads back).
        void MarkSaved(std::string_view path, const fg::AudioBankDefinition &onDisk);
        /// Goes back to the saved definition, as an undoable step.
        void Revert(std::string_view path);

        /// Adds @p event to @p bank and selects it.
        void AddEvent(std::string_view bank, fg::AudioBankEventDef event);
        void RemoveEvent(std::string_view bank, int index);
        void DuplicateEvent(std::string_view bank, int index);
        void MoveEvent(std::string_view from, int index, std::string_view to);
        /// Puts the event at @p path under @p folder ("SFX/Player", empty for the top),
        /// keeping its name unless another event there already has it.
        void ReparentEvent(std::string_view path, std::string_view folder);

      private:
        struct Bank
        {
            std::string path;
            fg::AudioBankDefinition working;
            fg::AudioBankDefinition saved;
            fg::AudioBankDefinition committed;
        };

        struct Change
        {
            std::string bank;
            fg::AudioBankDefinition before;
            fg::AudioBankDefinition after;
        };

        struct Step
        {
            std::vector<Change> changes;
            Selection before;
            Selection after;
        };

        [[nodiscard]] Bank *find(std::string_view path);
        [[nodiscard]] const Bank *find(std::string_view path) const;
        bool apply(std::deque<Step> &from, std::deque<Step> &to, bool undo);
        void clearHistory();

        std::vector<Bank> mBanks; ///< Sorted by path.
        std::deque<Step> mUndo;
        std::deque<Step> mRedo;
        Selection mCommittedSelection;
    };
} // namespace editoraudio

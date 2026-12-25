#pragma once

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>

/// A reversible editor action. Commands are executed before they are pushed. Undo and Redo
/// return false when the scene no longer matches what the command expects.
class ICommand
{
  public:
    virtual ~ICommand() = default;

    virtual bool Undo() = 0;
    virtual bool Redo() = 0;
};

/// Old -> new entity handles for entities that undo re-created. A command keeps the handles it
/// captured and resolves them through this map, so a child can find a parent that an earlier
/// undo re-created. Chains (A -> B -> C) are followed.
class EntityRemap
{
  public:
    void Record(fr::EntityHandle from, fr::EntityHandle to);

    /// The live entity @p handle refers to, following re-creations. Empty when it is gone.
    [[nodiscard]] std::optional<fr::Entity> Resolve(const fr::Registry &registry,
                                                    fr::EntityHandle handle) const;

    void Clear();

  private:
    struct HandleHash
    {
        std::size_t operator()(fr::EntityHandle handle) const noexcept
        {
            return std::hash<std::uint64_t>{}(
                (static_cast<std::uint64_t>(handle.entity) << 32) | handle.generation);
        }
    };

    std::unordered_map<fr::EntityHandle, fr::EntityHandle, HandleHash> mNewer;
};

/// Bounded undo/redo stack of ICommand. Not thread-safe: it belongs to the editor's main thread.
class CommandHistory
{
  public:
    static constexpr std::size_t kCapacity = 64;

    /// Adds an executed command. Clears the redo stack; the oldest command is dropped past
    /// kCapacity.
    void Push(std::unique_ptr<ICommand> command);

    /// Undoes the newest command. A command that cannot be undone means the scene changed
    /// outside the history: the whole history is dropped and false is returned.
    bool Undo();
    /// Redoes the newest undone command; same failure rule as Undo.
    bool Redo();

    /// Drops both stacks and the entity remap. Call whenever the scene is replaced.
    void Clear();

    [[nodiscard]] bool CanUndo() const
    {
        return !mUndo.empty();
    }

    [[nodiscard]] bool CanRedo() const
    {
        return !mRedo.empty();
    }

    /// Shared with the commands pushed into this history.
    [[nodiscard]] const skr::Arc<EntityRemap> &Remap() const
    {
        return mRemap;
    }

  private:
    std::deque<std::unique_ptr<ICommand>> mUndo;
    std::deque<std::unique_ptr<ICommand>> mRedo;
    skr::Arc<EntityRemap> mRemap = skr::MakeArc<EntityRemap>();
};

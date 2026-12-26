#include "CommandHistory.hpp"

void EntityRemap::Record(fr::EntityHandle from, fr::EntityHandle to)
{
    mNewer[from] = to;
}

std::optional<fr::Entity> EntityRemap::Resolve(const fr::Registry &registry,
                                               fr::EntityHandle handle) const
{
    // Bounded: a cycle cannot happen (every record points at a newer generation), but a
    // corrupted map must not hang the editor.
    for(std::size_t steps = 0; steps <= mNewer.size(); ++steps)
    {
        const auto found = mNewer.find(handle);
        if(found == mNewer.end())
        {
            break;
        }
        handle = found->second;
    }
    return registry.Resolve(handle);
}

void EntityRemap::Clear()
{
    mNewer.clear();
}

void CommandHistory::Push(std::unique_ptr<ICommand> command)
{
    if(!command)
    {
        return;
    }
    mRedo.clear();
    mUndo.push_back(std::move(command));
    while(mUndo.size() > kCapacity)
    {
        mUndo.pop_front();
    }
}

bool CommandHistory::Undo()
{
    if(mUndo.empty())
    {
        return false;
    }
    if(!mUndo.back()->Undo())
    {
        Clear();
        return false;
    }
    mRedo.push_back(std::move(mUndo.back()));
    mUndo.pop_back();
    return true;
}

bool CommandHistory::Redo()
{
    if(mRedo.empty())
    {
        return false;
    }
    if(!mRedo.back()->Redo())
    {
        Clear();
        return false;
    }
    mUndo.push_back(std::move(mRedo.back()));
    mRedo.pop_back();
    return true;
}

void CommandHistory::Clear()
{
    mUndo.clear();
    mRedo.clear();
    mCreated.clear();
    mRemap->Clear();
}

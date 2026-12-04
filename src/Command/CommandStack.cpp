#include "Command/CommandStack.hpp"
#include <stdexcept>

namespace fuse {
Change CreateActorCommand::execute(World& world) const {
    world.insert(actor);
    return {ChangeKind::Created, actor};
}
Change CreateActorCommand::undo(World& world) const {
    world.remove(actor.actor.id);
    return {ChangeKind::Removed, actor};
}
Change SetActorVisibilityCommand::execute(World& world) const {
    const auto actor = world.setVisibility(id, after);
    return {ChangeKind::Edited, actor};
}
Change SetActorVisibilityCommand::undo(World& world) const {
    const auto actor = world.setVisibility(id, before);
    return {ChangeKind::Edited, actor};
}

DocumentChange CommandStack::execute(World& world, Command command) {
    // Reserve first so recording a successful edit cannot fail to allocate.
    if (cursor_ == entries_.capacity()) entries_.reserve(cursor_ * 2 + 1);
    const auto execute = [&world](const auto& cmd) -> DocumentChange { return cmd.execute(world); };
    auto change = std::visit(execute, command);
    const auto redoBegin = entries_.begin() + cursor_;
    entries_.erase(redoBegin, entries_.end());
    if (saved_ && *saved_ > cursor_) saved_.reset();
    entries_.push_back(std::move(command));
    ++cursor_;
    return change;
}
DocumentChange CommandStack::undo(World& world) {
    if (!canUndo()) throw std::logic_error("Nothing to undo.");
    const auto& command = entries_[cursor_ - 1];
    const auto undo = [&world](const auto& cmd) -> DocumentChange { return cmd.undo(world); };
    auto change = std::visit(undo, command);
    --cursor_;
    return change;
}
DocumentChange CommandStack::redo(World& world) {
    if (!canRedo()) throw std::logic_error("Nothing to redo.");
    const auto& command = entries_[cursor_];
    const auto execute = [&world](const auto& cmd) -> DocumentChange { return cmd.execute(world); };
    auto change = std::visit(execute, command);
    ++cursor_;
    return change;
}
}

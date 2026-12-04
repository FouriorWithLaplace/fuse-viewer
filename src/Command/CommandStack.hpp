#pragma once

#include "Model/World.hpp"
#include <optional>
#include <vector>

namespace fuse {
struct Change {
    ChangeKind kind;
    ActorSnapshot actor;
};

struct CreateActorCommand {
    ActorSnapshot actor;
    Change execute(World&) const;
    Change undo(World&) const;
};

struct SetActorVisibilityCommand {
    ActorId id;
    bool before, after;
    Change execute(World&) const;
    Change undo(World&) const;
};

struct GraphChange {};
using DocumentChange = std::variant<Change, GraphChange>;

struct EditGraphCommand {
    GraphDocument before, after;
    GraphChange execute(World& world) const { world.graph_ = after; return {}; }
    GraphChange undo(World& world) const { world.graph_ = before; return {}; }
};
using Command = std::variant<CreateActorCommand, SetActorVisibilityCommand, EditGraphCommand>;

class CommandStack {
public:
    DocumentChange execute(World&, Command);
    DocumentChange undo(World&);
    DocumentChange redo(World&);
    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < entries_.size(); }
    bool dirty() const { return saved_ != cursor_; }
    void markSaved() { saved_ = cursor_; }
private:
    std::vector<Command> entries_;
    std::size_t cursor_ = 0;
    std::optional<std::size_t> saved_ = 0;
};
}

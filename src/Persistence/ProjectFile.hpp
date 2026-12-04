#pragma once
#include "Model/World.hpp"
#include <filesystem>

namespace fuse {
struct GraphMetadata;
class VscSession;
World loadWorld(const std::filesystem::path&, const GraphMetadata* = nullptr, VscSession* = nullptr);
enum class SaveMode { Create, Replace };
void writeWorld(const std::filesystem::path&, const World&, SaveMode);
}

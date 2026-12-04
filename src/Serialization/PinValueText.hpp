#pragma once
#include "Model/NodeGraph.hpp"

namespace fuse {
// Import/export of user-entered structured parameter text in Detail.
PinValue parsePinValueText(const std::string&);
std::string serializePinValueText(const PinValue&);
}

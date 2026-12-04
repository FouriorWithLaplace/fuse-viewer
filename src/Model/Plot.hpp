#pragma once

#include "Model/GraphEngine.hpp"

namespace fuse {
PlotSnapshotPtr makePlotSnapshot(const GraphMetadata&, const GraphNode&, const PinValue::Fields&);
}

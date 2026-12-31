#pragma once

#include "core/BoundedQueue.hpp"
#include "core/Frame.hpp"

namespace livim {

// Files use Block, because the temporal filters need every frame. Cameras use Drop.
using FrameQueue = BoundedQueue<FrameRef>;

} // namespace livim

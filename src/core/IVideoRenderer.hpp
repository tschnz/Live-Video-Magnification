#pragma once

#include "core/Frame.hpp"

namespace livim {

class LatestFrameMailbox;

// Lives in core/ so the pipeline stays Qt-free. The renderer pulls frames from the mailbox at its own
// pace.
class IVideoRenderer {
public:
    virtual ~IVideoRenderer() = default;

    virtual MemSpace preferredInputSpace() const = 0;

    virtual void bindMailbox(LatestFrameMailbox* mailbox) = 0;
};

} // namespace livim

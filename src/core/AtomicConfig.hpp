#pragma once

#include <atomic>
#include <memory>
#include <utility>

#include "core/AtomicSharedPtr.hpp"

namespace livim {

// The GUI publishes an immutable config, the processing thread reads it once per frame.
template <class T>
class AtomicConfig {
public:
    AtomicConfig() : cur_(std::make_shared<const T>()) {}
    explicit AtomicConfig(T initial) : cur_(std::make_shared<const T>(std::move(initial))) {}

    void publish(T value) {
        cur_.store(std::make_shared<const T>(std::move(value)), std::memory_order_release);
    }

    [[nodiscard]] std::shared_ptr<const T> read() const {
        return cur_.load(std::memory_order_acquire);
    }

private:
    AtomicSharedPtr<const T> cur_;
};

} // namespace livim

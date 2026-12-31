#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <utility>

namespace livim {

// Stand-in for std::atomic<std::shared_ptr<T>>, which libc++ lacks (LLVM issue #99980).
template <class T>
class AtomicSharedPtr {
public:
    AtomicSharedPtr() noexcept = default;
    AtomicSharedPtr(std::nullptr_t) noexcept {}
    AtomicSharedPtr(std::shared_ptr<T> p) noexcept : p_(std::move(p)) {}

    AtomicSharedPtr(const AtomicSharedPtr&)            = delete;
    AtomicSharedPtr& operator=(const AtomicSharedPtr&) = delete;

    // The memory_order arguments only mirror the std::atomic API. The mutex is a stronger barrier.
    [[nodiscard]] std::shared_ptr<T> load(std::memory_order = std::memory_order_seq_cst) const {
        std::lock_guard<std::mutex> lk(m_);
        return p_;
    }

    void store(std::shared_ptr<T> p, std::memory_order = std::memory_order_seq_cst) {
        std::shared_ptr<T> old; // its deleter must run outside the lock
        {
            std::lock_guard<std::mutex> lk(m_);
            old.swap(p_);
            p_ = std::move(p);
        }
    }

private:
    mutable std::mutex m_;
    std::shared_ptr<T> p_;
};

} // namespace livim

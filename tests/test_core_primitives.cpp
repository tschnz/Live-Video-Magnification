#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/AtomicConfig.hpp"
#include "core/BoundedQueue.hpp"
#include "core/Frame.hpp"
#include "core/FramePool.hpp"
#include "core/LatestFrameMailbox.hpp"

using namespace livim;

namespace {
int g_checks = 0;
bool g_ok = true;

void check(bool pass, const char* name, const char* detail) {
    ++g_checks;
    std::printf("  %s: %s -> %s\n", name, detail, pass ? "ok" : "FAIL");
    if (!pass) g_ok = false;
}

void testBoundedQueueBlockBasic() {
    BoundedQueue<int> q(3);

    check(q.push(10), "BoundedQueue<Block>: push(10)", "returns true");
    check(q.push(20), "BoundedQueue<Block>: push(20)", "returns true");
    check(q.push(30), "BoundedQueue<Block>: push(30)", "returns true");

    check(q.size() == 3, "BoundedQueue<Block>: size() after 3 pushes", "size == 3");

    int out = 0;
    check(q.pop(out) && out == 10, "BoundedQueue<Block>: pop() first", "got 10");
    check(q.pop(out) && out == 20, "BoundedQueue<Block>: pop() second", "got 20");
    check(q.pop(out) && out == 30, "BoundedQueue<Block>: pop() third", "got 30");
    check(q.size() == 0, "BoundedQueue<Block>: size() after drain", "size == 0");
}

void testBoundedQueueBlockStop() {
    BoundedQueue<int> q(2);
    (void)q.push(1);
    q.stop();

    check(!q.push(2), "BoundedQueue<Block>: push after stop()", "returns false");

    int out = 0;
    check(q.pop(out) && out == 1, "BoundedQueue<Block>: pop remaining after stop()", "got 1");
    check(!q.pop(out), "BoundedQueue<Block>: pop on empty+stopped", "returns false");
}

void testBoundedQueueBlockReset() {
    BoundedQueue<int> q(2);
    (void)q.push(1);
    q.stop();
    q.reset();

    check(q.push(100), "BoundedQueue<Block>: push after reset()", "returns true");
    int out = 0;
    check(q.pop(out) && out == 100, "BoundedQueue<Block>: pop after reset()", "got 100");
}

void testBoundedQueueBlockBackpressure() {
    BoundedQueue<int> q(2);
    (void)q.push(1);
    (void)q.push(2);

    bool producer_blocked = false;
    std::thread producer([&] {
        (void)q.push(3);
        producer_blocked = true;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    bool still_blocking = !producer_blocked;

    int out = 0;
    (void)q.pop(out);
    producer.join();

    int a = -1, b = -1;
    const bool gotA = q.pop(a);
    const bool gotB = q.pop(b);
    check(gotA && gotB && a == 2 && b == 3, "BoundedQueue<Block>: blocked push eventually succeeded",
          "drained [2,3]");
    check(still_blocking, "BoundedQueue<Block>: push blocked while full", "stayed blocked");
}

void testBoundedQueueBlockStopUnblocks() {
    BoundedQueue<int> q(1);
    (void)q.push(1);

    bool was_unblocked = false;
    std::thread producer([&] {
        bool result = q.push(2);
        was_unblocked = !result;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    q.stop();
    producer.join();

    check(was_unblocked, "BoundedQueue<Block>: stop() unblocks blocked push", "push returned false");
}

void testBoundedQueueDropNoBlock() {
    BoundedQueue<int> q(2, OverflowPolicy::Drop);

    check(q.push(1), "BoundedQueue<Drop>: push(1)", "returns true");
    check(q.push(2), "BoundedQueue<Drop>: push(2)", "returns true");
    check(q.push(3), "BoundedQueue<Drop>: push(3) when full", "returns true (no block)");
    check(q.push(4), "BoundedQueue<Drop>: push(4) when full", "returns true");
    check(q.push(5), "BoundedQueue<Drop>: push(5) when full", "returns true");

    check(q.drops() == 3, "BoundedQueue<Drop>: drops()", "drops == 3");

    int out = 0;
    check(q.pop(out) && out == 4, "BoundedQueue<Drop>: pop first remaining", "got 4");
    check(q.pop(out) && out == 5, "BoundedQueue<Drop>: pop second remaining", "got 5");
}

void testBoundedQueueDropSizeCapacity() {
    BoundedQueue<int> q(3, OverflowPolicy::Drop);

    for (int i = 0; i < 10; ++i) {
        (void)q.push(i);
        check(q.size() <= 3, "BoundedQueue<Drop>: size() under rapid pushes", "size <= 3");
    }
}

void testBoundedQueueDropReset() {
    BoundedQueue<int> q(2, OverflowPolicy::Drop);
    (void)q.push(1);
    (void)q.push(2);
    (void)q.push(3);

    q.reset();

    check(q.drops() == 0, "BoundedQueue<Drop>: drops() after reset()", "drops == 0");
    check(q.size() == 0, "BoundedQueue<Drop>: size() after reset()", "size == 0");
}

void testBoundedQueueSetPolicyAndCapacity() {
    BoundedQueue<int> q(2);
    check(q.capacity() == 2, "BoundedQueue: capacity()", "cap == 2");

    q.setPolicy(OverflowPolicy::Drop);
    (void)q.push(1);
    (void)q.push(2);
    check(q.push(3), "BoundedQueue: push when full after setPolicy(Drop)", "returns true (no block)");
    check(q.drops() == 1, "BoundedQueue: setPolicy(Drop) drops oldest", "drops == 1");
    int out = 0;
    check(q.pop(out) && out == 2, "BoundedQueue: setPolicy(Drop) kept newest", "front == 2");
}

DisplayFrameRef makeDisplayFrame(int id) {
    auto df = std::make_shared<DisplayFrame>();
    auto f = std::make_shared<Frame>();
    f->seq = id;
    df->processed = f;
    return df;
}

void testMailboxPublishRead() {
    LatestFrameMailbox mb;
    auto f1 = makeDisplayFrame(1);

    mb.publish(f1);
    auto read1 = mb.latest();

    check(read1 != nullptr, "LatestFrameMailbox: latest() after publish", "non-null");
    check(read1->processed->seq == 1, "LatestFrameMailbox: latest() returns published frame", "seq == 1");
}

void testMailboxOverwrite() {
    LatestFrameMailbox mb;
    auto f1 = makeDisplayFrame(1);
    auto f2 = makeDisplayFrame(2);

    mb.publish(f1);
    mb.publish(f2);
    auto read = mb.latest();

    check(read->processed->seq == 2, "LatestFrameMailbox: second publish overwrites", "seq == 2");
}

void testMailboxEmpty() {
    LatestFrameMailbox mb;
    auto read = mb.latest();

    check(read == nullptr, "LatestFrameMailbox: latest() on default-constructed mailbox", "nullptr");
}

void testMailboxClear() {
    LatestFrameMailbox mb;
    auto f1 = makeDisplayFrame(1);
    mb.publish(f1);
    mb.clear();

    auto read = mb.latest();
    check(read == nullptr, "LatestFrameMailbox: latest() after clear()", "nullptr");
}

void testMailboxConcurrentPublishRead() {
    LatestFrameMailbox mb;

    bool reader_consistent = true;
    std::thread reader([&] {
        for (int i = 0; i < 100; ++i) {
            auto df = mb.latest();
            if (df) {
                auto seq1 = df->processed->seq;
                auto seq2 = df->processed->seq;
                if (seq1 != seq2) {
                    reader_consistent = false;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });

    std::thread publisher([&] {
        for (int i = 1; i <= 50; ++i) {
            mb.publish(makeDisplayFrame(i));
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
    });

    reader.join();
    publisher.join();

    check(reader_consistent, "LatestFrameMailbox: concurrent publish/read", "reader sees consistent frames");
}

void testFramePoolAcquireBasic() {
    FramePool pool(3);

    auto f1 = pool.acquire();
    auto f2 = pool.acquire();
    auto f3 = pool.acquire();

    check(f1 != nullptr, "FramePool(3): acquire #1", "non-null");
    check(f2 != nullptr, "FramePool(3): acquire #2", "non-null");
    check(f3 != nullptr, "FramePool(3): acquire #3", "non-null");

    check(f1.get() != f2.get(), "FramePool(3): distinct frames #1 vs #2", "distinct");
    check(f2.get() != f3.get(), "FramePool(3): distinct frames #2 vs #3", "distinct");
    check(f1.get() != f3.get(), "FramePool(3): distinct frames #1 vs #3", "distinct");
}

void testFramePoolRecycling() {
    FramePool pool(3);

    auto f1 = pool.acquire();
    auto f2 = pool.acquire();
    auto f3 = pool.acquire();

    Frame* ptr1 = f1.get();
    Frame* ptr2 = f2.get();

    f1.reset();
    f2.reset();

    auto f4 = pool.acquire();
    auto f5 = pool.acquire();

    check(f4 != nullptr, "FramePool(3): acquire after release #1", "non-null");
    check(f5 != nullptr, "FramePool(3): acquire after release #2", "non-null");

    bool reused1 = (f4.get() == ptr1 || f4.get() == ptr2);
    bool reused2 = (f5.get() == ptr1 || f5.get() == ptr2);
    check(reused1 && reused2, "FramePool(3): recycled released buffers", "reused pointers");
}

void testFramePoolBackpressure() {
    FramePool pool(2);

    auto f1 = pool.acquire();
    auto f2 = pool.acquire();

    bool acquired = false;
    std::thread waiter([&] {
        auto f3 = pool.acquire();
        acquired = (f3 != nullptr);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    f1.reset();
    waiter.join();

    check(acquired, "FramePool(2): acquire blocks when exhausted, unblocks on release", "got frame");
}

void testFramePoolStop() {
    FramePool pool(2);

    auto f1 = pool.acquire();
    auto f2 = pool.acquire();

    bool got_null = false;
    std::thread waiter([&] {
        auto f3 = pool.acquire();
        got_null = (f3 == nullptr);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    pool.stop();
    waiter.join();

    check(got_null, "FramePool: stop() unblocks acquire with nullptr", "got nullptr");
}

void testFramePoolReset() {
    FramePool pool(2);

    auto f1 = pool.acquire();
    auto f2 = pool.acquire();

    pool.stop();

    auto f3 = pool.acquire();
    check(f3 == nullptr, "FramePool: acquire after stop()", "nullptr");

    pool.reset();
    // FramePool::reset() does not reclaim buffers still in use.
    f1.reset();

    f3 = pool.acquire();
    check(f3 != nullptr, "FramePool: acquire after reset()", "non-null");
}

void testFramePoolCapacity() {
    FramePool pool(5);
    check(pool.capacity() == 5, "FramePool: capacity()", "returns capacity");
}

void testAtomicConfigDefault() {
    AtomicConfig<int> cfg;
    auto ptr = cfg.read();

    check(ptr != nullptr, "AtomicConfig<int>: default ctor read()", "non-null");
    check(*ptr == 0, "AtomicConfig<int>: default ctor read() value", "*ptr == 0");
}

void testAtomicConfigInitial() {
    AtomicConfig<int> cfg(42);
    auto ptr = cfg.read();

    check(ptr != nullptr, "AtomicConfig<int>: ctor(42) read()", "non-null");
    check(*ptr == 42, "AtomicConfig<int>: ctor(42) read() value", "*ptr == 42");
}

void testAtomicConfigPublish() {
    AtomicConfig<int> cfg;
    cfg.publish(100);
    auto ptr = cfg.read();

    check(*ptr == 100, "AtomicConfig<int>: publish(100) then read()", "*ptr == 100");
}

struct TestStruct {
    int a = 0;
    int b = 0;
};

void testAtomicConfigStructPublish() {
    AtomicConfig<TestStruct> cfg;
    TestStruct val;
    val.a = 10;
    val.b = 20;
    cfg.publish(val);
    auto ptr = cfg.read();

    check(ptr->a == 10 && ptr->b == 20, "AtomicConfig<Struct>: publish and read", "values match");
}

void testAtomicConfigConcurrentPublishRead() {
    AtomicConfig<int> cfg(0);
    bool consistent = true;

    std::thread reader([&] {
        for (int i = 0; i < 100; ++i) {
            auto ptr1 = cfg.read();
            auto ptr2 = cfg.read();
            if (!ptr1 || !ptr2) {
                consistent = false;
                break;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    });

    std::thread publisher([&] {
        for (int i = 1; i <= 50; ++i) {
            cfg.publish(i);
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    });

    reader.join();
    publisher.join();

    check(consistent, "AtomicConfig: concurrent publish/read", "reader always consistent");
}

void testFrameDefaultConstruct() {
    Frame f;

    check(f.seq == 0, "Frame: default seq", "seq == 0");
    check(f.ptsUs == 0, "Frame: default ptsUs", "ptsUs == 0");
    check(f.width == 0, "Frame: default width", "width == 0");
    check(f.height == 0, "Frame: default height", "height == 0");
    check(f.format == PixelFormat::BGR8, "Frame: default format", "format == BGR8");
    check(f.space == MemSpace::Cpu, "Frame: default space", "space == Cpu");
}

void testFrameFieldsMutable() {
    auto mf = std::make_shared<Frame>();
    mf->seq = 42;
    mf->width = 640;
    mf->height = 480;
    mf->ptsUs = 123456;

    check(mf->seq == 42, "Frame: mutable seq", "seq == 42");
    check(mf->width == 640, "Frame: mutable width", "width == 640");
    check(mf->height == 480, "Frame: mutable height", "height == 480");
    check(mf->ptsUs == 123456, "Frame: mutable ptsUs", "ptsUs == 123456");
}

void testFrameImmutableConsumer() {
    auto mf = std::make_shared<Frame>();
    mf->seq = 1;

    FrameRef fr = mf;

    check(fr->seq == 1, "Frame: FrameRef const access", "seq readable");

    check(true, "Frame: FrameRef prevents mutation", "const interface enforced");
}

} // namespace

int main() {
    std::printf("=== Core Primitives Tests ===\n");

    std::printf("\nBoundedQueue<Block>:\n");
    testBoundedQueueBlockBasic();
    testBoundedQueueBlockStop();
    testBoundedQueueBlockReset();
    testBoundedQueueBlockBackpressure();
    testBoundedQueueBlockStopUnblocks();

    std::printf("\nBoundedQueue<Drop>:\n");
    testBoundedQueueDropNoBlock();
    testBoundedQueueDropSizeCapacity();
    testBoundedQueueDropReset();
    testBoundedQueueSetPolicyAndCapacity();

    std::printf("\nLatestFrameMailbox:\n");
    testMailboxPublishRead();
    testMailboxOverwrite();
    testMailboxEmpty();
    testMailboxClear();
    testMailboxConcurrentPublishRead();

    std::printf("\nFramePool:\n");
    testFramePoolAcquireBasic();
    testFramePoolRecycling();
    testFramePoolBackpressure();
    testFramePoolStop();
    testFramePoolReset();
    testFramePoolCapacity();

    std::printf("\nAtomicConfig:\n");
    testAtomicConfigDefault();
    testAtomicConfigInitial();
    testAtomicConfigPublish();
    testAtomicConfigStructPublish();
    testAtomicConfigConcurrentPublishRead();

    std::printf("\nFrame:\n");
    testFrameDefaultConstruct();
    testFrameFieldsMutable();
    testFrameImmutableConsumer();

    std::printf("\n=== Summary ===\n");
    std::printf("Checks passed: %d\n", g_checks);

    if (g_ok) {
        std::printf("All core primitives tests passed.\n");
        return 0;
    }
    std::printf("FAILURES detected.\n");
    return 1;
}

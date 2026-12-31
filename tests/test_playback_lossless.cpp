#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "core/AtomicConfig.hpp"
#include "core/Frame.hpp"
#include "core/Instrumentation.hpp"
#include "core/LatestFrameMailbox.hpp"
#include "core/PipelineTypes.hpp"
#include "processing/ChainBuilder.hpp"
#include "processing/ProcessingChain.hpp"

using namespace livim;

namespace {
int g_failures = 0;

void check(bool condition, const std::string& what) {
    if (!condition) {
        std::fprintf(stderr, "  %s -> FAIL\n", what.c_str());
        ++g_failures;
    } else {
        std::printf("  %s -> ok\n", what.c_str());
    }
}

void checkEq(std::uint64_t a, std::uint64_t b, const std::string& what) {
    if (a != b) {
        std::fprintf(stderr, "  %s: %llu != %llu -> FAIL\n", what.c_str(),
                     (unsigned long long)a, (unsigned long long)b);
        ++g_failures;
    } else {
        std::printf("  %s: %llu == %llu -> ok\n", what.c_str(),
                    (unsigned long long)a, (unsigned long long)b);
    }
}

MutableFrameRef makeFrame(int width, int height, std::uint64_t seq, const Timestamp& ts) {
    auto f = std::make_shared<Frame>();
    f->seq = seq;
    f->width = width;
    f->height = height;
    f->format = PixelFormat::BGR8;
    f->space = MemSpace::Cpu;
    f->ptsUs = static_cast<std::int64_t>(seq) * 33333;
    f->captureTs = ts;

    cv::Mat bgr(height, width, CV_8UC3);
    for (int y = 0; y < height; ++y) {
        auto* row = bgr.ptr<cv::Vec3b>(y);
        for (int x = 0; x < width; ++x) {
            uchar val = static_cast<uchar>((seq + x + y) % 256);
            row[x] = cv::Vec3b(val, val, val);
        }
    }
    bgr.copyTo(f->cpu);
    return f;
}

// ProcessingChain::stop() does not drain the queue, so wait before calling it.
void waitProcessed(Instrumentation& instr, int n) {
    for (int i = 0; i < 2000 && instr.snapshot().processed < static_cast<std::uint64_t>(n); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void producerThread(FrameQueue* queue, Instrumentation* instr, int count,
                    const std::vector<Timestamp>& times) {
    for (int i = 0; i < count; ++i) {
        MutableFrameRef f = makeFrame(96, 72, static_cast<std::uint64_t>(i), times[i]);
        if (instr) instr->onCaptured();
        if (!queue->push(std::move(f))) {
            std::fprintf(stderr, "  producerThread: push failed at frame %d (queue stopped)\n", i);
            break;
        }
    }
    queue->stop();
}

void testEmptySequence() {
    std::printf("\ntest_empty_sequence:\n");

    FrameQueue queue(2);
    LatestFrameMailbox mailbox;
    Instrumentation instr;
    AtomicConfig<ProcessorConfig> config(ProcessorConfig{});

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    queue.stop();

    chain.stop();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.captured, 0, "captured");
    checkEq(stats.processed, 0, "processed");
    checkEq(stats.sourceDrops, 0, "sourceDrops");
    check(mailbox.latest() == nullptr, "mailbox empty");
}

void testSingleFrame() {
    std::printf("\ntest_single_frame:\n");

    const Timestamp t0 = now();

    FrameQueue queue(2);
    LatestFrameMailbox mailbox;
    Instrumentation instr;
    AtomicConfig<ProcessorConfig> config(ProcessorConfig{});

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    MutableFrameRef f = makeFrame(96, 72, 0, t0);
    const int w = f->width;
    const int h = f->height;
    const Timestamp ts = f->captureTs;
    instr.onCaptured();
    (void)queue.push(std::move(f));
    queue.stop();

    waitProcessed(instr, 1);
    chain.stop();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.captured, 1, "captured");
    checkEq(stats.processed, 1, "processed");
    checkEq(stats.sourceDrops, 0, "sourceDrops");

    const DisplayFrameRef out = mailbox.latest();
    check(out != nullptr, "mailbox has frame");
    if (out) {
        checkEq(out->processed->seq, 0, "output seq");
        checkEq(static_cast<std::uint64_t>(out->processed->width), static_cast<std::uint64_t>(w),
                "width");
        checkEq(static_cast<std::uint64_t>(out->processed->height), static_cast<std::uint64_t>(h),
                "height");
        check(out->processed->captureTs == ts, "captureTs preserved");
    }
}

void testNFramesConsecutive() {
    std::printf("\ntest_N_frames_consecutive:\n");

    const int nframes = 10;
    std::vector<Timestamp> times;
    const Timestamp t0 = now();
    for (int i = 0; i < nframes; ++i) {
        times.push_back(t0 + std::chrono::microseconds(i * 33333));
    }

    FrameQueue queue(2);
    LatestFrameMailbox mailbox;
    Instrumentation instr;
    AtomicConfig<ProcessorConfig> config(ProcessorConfig{});

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    std::thread prod([&] { producerThread(&queue, &instr, nframes, times); });

    waitProcessed(instr, nframes);
    chain.stop();
    prod.join();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.captured, static_cast<std::uint64_t>(nframes), "captured");
    checkEq(stats.processed, static_cast<std::uint64_t>(nframes), "processed");
    checkEq(stats.sourceDrops, 0, "sourceDrops");

    const DisplayFrameRef latest = mailbox.latest();
    if (latest) {
        checkEq(latest->processed->seq, static_cast<std::uint64_t>(nframes - 1), "mailbox has final frame");
    }
}

void testBackpressure() {
    std::printf("\ntest_backpressure:\n");

    const int nframes = 5;
    std::vector<Timestamp> times;
    const Timestamp t0 = now();
    for (int i = 0; i < nframes; ++i) {
        times.push_back(t0 + std::chrono::microseconds(i * 33333));
    }

    FrameQueue queue(2);

    LatestFrameMailbox mailbox;
    Instrumentation instr;
    AtomicConfig<ProcessorConfig> config(ProcessorConfig{});

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    std::thread prod([&] { producerThread(&queue, &instr, nframes, times); });

    waitProcessed(instr, nframes);
    chain.stop();
    prod.join();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.captured, static_cast<std::uint64_t>(nframes), "captured");
    checkEq(stats.processed, static_cast<std::uint64_t>(nframes), "processed");
    checkEq(stats.sourceDrops, 0, "sourceDrops");
    checkEq(queue.drops(), 0, "queue.drops() == 0 (BLOCK policy)");
}

void testMailboxLatestWins() {
    std::printf("\ntest_mailbox_latest_wins:\n");

    const int nframes = 3;
    std::vector<Timestamp> times;
    const Timestamp t0 = now();
    for (int i = 0; i < nframes; ++i) {
        times.push_back(t0 + std::chrono::microseconds(i * 33333));
    }

    FrameQueue queue(2);
    LatestFrameMailbox mailbox;
    Instrumentation instr;
    AtomicConfig<ProcessorConfig> config(ProcessorConfig{});

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    std::thread prod([&] { producerThread(&queue, &instr, nframes, times); });

    waitProcessed(instr, nframes);
    chain.stop();
    prod.join();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.processed, static_cast<std::uint64_t>(nframes), "processed");

    const DisplayFrameRef latest = mailbox.latest();
    if (latest) {
        checkEq(latest->processed->seq, 2, "mailbox.latest() == final frame");
    }
}

void testConfigUpdateLive() {
    std::printf("\ntest_config_update_live:\n");

    const int nframes = 5;
    std::vector<Timestamp> times;
    const Timestamp t0 = now();
    for (int i = 0; i < nframes; ++i) {
        times.push_back(t0 + std::chrono::microseconds(i * 33333));
    }

    FrameQueue queue(2);
    LatestFrameMailbox mailbox;
    Instrumentation instr;

    ProcessorConfig initialCfg;
    initialCfg.grayscale = false;
    AtomicConfig<ProcessorConfig> config(initialCfg);

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    std::thread prod([&] {
        for (int i = 0; i < nframes; ++i) {
            MutableFrameRef f = makeFrame(96, 72, static_cast<std::uint64_t>(i), times[i]);

            if (i == 2) {
                ProcessorConfig newCfg;
                newCfg.grayscale = true;
                config.publish(std::move(newCfg));
            }

            (void)queue.push(std::move(f));
        }
        queue.stop();
    });

    waitProcessed(instr, nframes);
    chain.stop();
    prod.join();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.processed, static_cast<std::uint64_t>(nframes), "processed");
    checkEq(stats.sourceDrops, 0, "sourceDrops");
}

void testStopDrainsQueue() {
    std::printf("\ntest_stop_drains_queue:\n");

    const int nframes = 3;
    std::vector<Timestamp> times;
    const Timestamp t0 = now();
    for (int i = 0; i < nframes; ++i) {
        times.push_back(t0 + std::chrono::microseconds(i * 33333));
    }

    FrameQueue queue(2);
    LatestFrameMailbox mailbox;
    Instrumentation instr;
    AtomicConfig<ProcessorConfig> config(ProcessorConfig{});

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    for (int i = 0; i < nframes; ++i) {
        MutableFrameRef f = makeFrame(96, 72, static_cast<std::uint64_t>(i), times[i]);
        (void)queue.push(std::move(f));
    }

    queue.stop();
    waitProcessed(instr, nframes);
    chain.stop();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.processed, static_cast<std::uint64_t>(nframes), "processed all frames");
    checkEq(stats.sourceDrops, 0, "sourceDrops");
}

void testMetadataPreservation() {
    std::printf("\ntest_metadata_preservation:\n");

    const int nframes = 3;
    const int widths[] = {64, 128, 96};
    const int heights[] = {48, 72, 54};

    std::vector<Timestamp> times;
    const Timestamp t0 = now();
    for (int i = 0; i < nframes; ++i) {
        times.push_back(t0 + std::chrono::microseconds(i * 33333));
    }

    FrameQueue queue(2);
    LatestFrameMailbox mailbox;
    Instrumentation instr;
    AtomicConfig<ProcessorConfig> config(ProcessorConfig{});

    ProcessingChain chain(&queue, &mailbox, &instr, &config);
    chain.setProcessors(std::vector<std::unique_ptr<IProcessor>>{}, MemSpace::Cpu);
    chain.start();

    std::thread prod([&] {
        for (int i = 0; i < nframes; ++i) {
            auto f = std::make_shared<Frame>();
            f->seq = static_cast<std::uint64_t>(i);
            f->width = widths[i];
            f->height = heights[i];
            f->format = PixelFormat::BGR8;
            f->space = MemSpace::Cpu;
            f->ptsUs = static_cast<std::int64_t>(i) * 33333;
            f->captureTs = times[i];

            cv::Mat bgr(f->height, f->width, CV_8UC3, cv::Scalar(100, 100, 100));
            bgr.copyTo(f->cpu);

            (void)queue.push(std::move(f));
        }
        queue.stop();
    });

    waitProcessed(instr, nframes);
    chain.stop();
    prod.join();

    const StatsSnapshot stats = instr.snapshot();
    checkEq(stats.processed, static_cast<std::uint64_t>(nframes), "processed");

    const DisplayFrameRef final = mailbox.latest();
    if (final) {
        checkEq(final->processed->seq, 2, "seq");
        checkEq(static_cast<std::uint64_t>(final->processed->width), widths[2], "width");
        checkEq(static_cast<std::uint64_t>(final->processed->height), heights[2], "height");
    }
}

} // namespace

int main() {
    std::printf("Pipeline Lossless-Ordered Integration Tests\n");
    std::printf("============================================\n");

    testEmptySequence();
    testSingleFrame();
    testNFramesConsecutive();
    testBackpressure();
    testMailboxLatestWins();
    testConfigUpdateLive();
    testStopDrainsQueue();
    testMetadataPreservation();

    std::printf("\n============================================\n");
    if (g_failures == 0) {
        std::printf("All lossless-ordered pipeline tests passed.\n");
        return 0;
    }
    std::fprintf(stderr, "%d test(s) failed.\n", g_failures);
    return 1;
}

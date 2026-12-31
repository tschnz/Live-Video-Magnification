#pragma once

namespace livim {

// Runs a small compute shader once and caches whether the result was right.
bool hasUsableWebGpu();

// nullptr when the GPU engine can run, otherwise a short reason without a trailing period.
const char* gpuUnavailableReason();

} // namespace livim

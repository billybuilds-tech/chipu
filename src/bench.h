// A short processor benchmark. One unit of work is a fixed piece of floating
// point math plus a fixed piece of integer math, and the score is units per
// second, so twice the score is twice the work.
#pragma once
#include <cstdint>
#include <functional>

#include "topology.h"

struct BenchResult {
    double single, multi;
    double singleMHz;  // median clock during the one-thread run
    int threads;
};

uint32_t benchUnit(uint32_t seed);  // exposed for the tests

// progress gets values from 0 to 1. Returns false when *cancel became nonzero.
bool runBench(const Topology& t, double tscMHz, const std::function<void(double)>& progress,
              volatile long* cancel, BenchResult* out);

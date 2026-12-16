// Core clocks measured from user mode.
//
// The usual way to get a clock speed is to read the APERF and MPERF registers,
// which needs a kernel driver. Here each core runs a chain of dependent 32-bit
// multiplications instead. One multiplication takes 3 cycles on Intel cores
// since Nehalem, on Intel E-cores and on AMD Zen, and none can start before the
// one in front has finished, so the length of the chain gives the cycle count.
// The time stamp counter gives the elapsed time. The 64-bit form would not do:
// it takes 5 cycles on E-cores and 4 on the first Zen.
#pragma once
#include <cstdint>
#include <vector>

#include "topology.h"

class TscClock {
public:
    TscClock();
    // Compares the TSC with the Windows performance counter over the whole time
    // since construction, so the answer gets better the longer the program runs.
    double mhz() const;

private:
    uint64_t tsc0_;
    int64_t qpc0_;
};

// Clock of the core the calling thread runs on. Takes about a millisecond.
double measureCurrentCore(double tscMHz);

// Pins the calling thread to the core, measures, and restores the affinity.
double measureCore(const Core& core, double tscMHz);

struct BusEstimate {
    double multiplier;
    double busMHz;
    bool fromMeasurement;  // false: busMHz is the nominal 100 MHz
};

// Splits a core clock into multiplier x bus clock. The multiplier register is
// out of reach, so this uses the fact that the bus runs close to 100 MHz on
// Intel since Sandy Bridge and on AMD Zen.
BusEstimate estimateBus(double coreMHz);

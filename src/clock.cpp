#include "clock.h"

#include <windows.h>
#include <x86intrin.h>

#include <algorithm>
#include <cmath>
#include <cstring>

static void readBoth(uint64_t* tsc, int64_t* qpc) {
    // Keep the tightest of a few pairs so that an interrupt between the two
    // reads does not end up in the calibration.
    uint64_t best = ~0ull;
    for (int i = 0; i < 16; i++) {
        LARGE_INTEGER q;
        uint64_t a = __rdtsc();
        QueryPerformanceCounter(&q);
        uint64_t b = __rdtsc();
        if (b - a < best) {
            best = b - a;
            *tsc = a + (b - a) / 2;
            *qpc = q.QuadPart;
        }
    }
}

TscClock::TscClock() { readBoth(&tsc0_, &qpc0_); }

double TscClock::mhz() const {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    uint64_t tsc = 0;
    int64_t qpc = 0;
    readBoth(&tsc, &qpc);
    double seconds = double(qpc - qpc0_) / f.QuadPart;
    if (seconds < 0.02) {
        Sleep(30);
        return mhz();
    }
    return (tsc - tsc0_) / seconds / 1e6;
}

static const int kLinksPerLoop = 8;
static const int kCyclesPerLink = 3;

static void multiplyChain(uint64_t loops) {
    uint32_t x = 3;
    const uint32_t y = 5;
    __asm__ volatile(
        "1:\n\t"
        "imull %2, %0\n\t"
        "imull %2, %0\n\t"
        "imull %2, %0\n\t"
        "imull %2, %0\n\t"
        "imull %2, %0\n\t"
        "imull %2, %0\n\t"
        "imull %2, %0\n\t"
        "imull %2, %0\n\t"
        "decq %1\n\t"
        "jnz 1b"
        : "+r"(x), "+r"(loops)
        : "r"(y)
        : "cc");
}

double measureCurrentCore(double tscMHz) {
    const uint64_t loops = 2000;  // 48,000 cycles, 10 to 60 microseconds
    const double cycles = double(loops) * kLinksPerLoop * kCyclesPerLink;

    multiplyChain(8000);  // lets an idle core leave its sleep state

    // An interrupt can only make a run look slower, so the fastest of several
    // runs is the one that was left alone.
    uint64_t best = ~0ull;
    for (int i = 0; i < 12; i++) {
        _mm_lfence();
        uint64_t a = __rdtsc();
        _mm_lfence();
        multiplyChain(loops);
        _mm_lfence();
        uint64_t b = __rdtsc();
        best = std::min(best, b - a);
    }
    return cycles * tscMHz / best;
}

double measureCore(const Core& core, double tscMHz) {
    GROUP_AFFINITY want, old;
    memset(&want, 0, sizeof want);
    want.Group = core.group;
    want.Mask = core.mask & (~core.mask + 1);  // first thread of the core
    if (!SetThreadGroupAffinity(GetCurrentThread(), &want, &old)) return 0;
    double mhz = measureCurrentCore(tscMHz);
    SetThreadGroupAffinity(GetCurrentThread(), &old, NULL);
    return mhz;
}

BusEstimate estimateBus(double coreMHz) {
    BusEstimate e;
    e.multiplier = std::floor(coreMHz / 100 + 0.5);
    e.busMHz = 100;
    e.fromMeasurement = false;
    if (e.multiplier < 1) {
        e.multiplier = coreMHz / 100;
        return e;
    }
    // A sample taken while the clock was changing gives no whole multiplier.
    double bus = coreMHz / e.multiplier;
    if (std::fabs(bus - 100) < 0.6) {
        e.busMHz = bus;
        e.fromMeasurement = true;
    } else {
        e.multiplier = coreMHz / 100;
    }
    return e;
}

#include "bench.h"

#include <windows.h>

#include <algorithm>
#include <vector>

#include "clock.h"

static uint32_t mandelbrotWork(uint32_t seed) {
    double offset = (seed & 7) * 1e-4;
    uint32_t total = 0;
    for (int row = 0; row < 24; row++) {
        for (int col = 0; col < 32; col++) {
            double cr = -2.0 + col * (2.6 / 32) + offset, ci = -1.2 + row * (2.4 / 24);
            double zr = 0, zi = 0;
            int n = 0;
            while (n < 100 && zr * zr + zi * zi < 4) {
                double next = zr * zr - zi * zi + cr;
                zi = 2 * zr * zi + ci;
                zr = next;
                n++;
            }
            total += n;
        }
    }
    return total;
}

// Fills a table that fits in the L1 cache, then sorts it. The sort is full of
// branches the processor has to guess.
static uint32_t sortWork(uint32_t seed) {
    uint32_t v[512];
    uint32_t x = seed * 2654435761u + 1;
    for (uint32_t& e : v) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        e = x;
    }
    for (int gap = 256; gap > 0; gap /= 2) {
        for (int i = gap; i < 512; i++) {
            uint32_t e = v[i];
            int j = i;
            for (; j >= gap && v[j - gap] > e; j -= gap) v[j] = v[j - gap];
            v[j] = e;
        }
    }
    uint32_t h = 0;
    for (uint32_t e : v) h = (h << 7 | h >> 25) ^ e;
    return h;
}

uint32_t benchUnit(uint32_t seed) { return mandelbrotWork(seed) * 31 + sortWork(seed); }

namespace {

const int kRunMs = 4000;

struct Worker {
    volatile long* stop;
    GROUP_AFFINITY affinity;
    uint32_t sink;
    double unitsPerSecond;
};

double nowSeconds() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return double(t.QuadPart) / f.QuadPart;
}

DWORD WINAPI work(void* arg) {
    Worker* w = (Worker*)arg;
    if (w->affinity.Mask) SetThreadGroupAffinity(GetCurrentThread(), &w->affinity, NULL);
    uint32_t seed = 0;
    double start = nowSeconds();
    while (!*w->stop) {
        for (int i = 0; i < 8; i++) w->sink ^= benchUnit(seed++);
    }
    w->unitsPerSecond = seed / (nowSeconds() - start);
    return 0;
}

}  // namespace

bool runBench(const Topology& t, double tscMHz, const std::function<void(double)>& progress,
              volatile long* cancel, BenchResult* out) {
    // One thread, left to the scheduler, which picks the fastest core.
    uint32_t sink = 0, units = 0;
    double start = nowSeconds(), elapsed = 0, lastReport = 0;
    std::vector<double> clocks;
    while (elapsed < kRunMs / 1000.0) {
        for (int i = 0; i < 8; i++) sink ^= benchUnit(units++);
        elapsed = nowSeconds() - start;
        if (*cancel) return false;
        if (elapsed - lastReport > 0.1) {
            lastReport = elapsed;
            clocks.push_back(measureCurrentCore(tscMHz));  // well under 1% of the run
            progress(elapsed * 1000 / kRunMs / 2);
        }
    }
    out->single = units / elapsed;
    std::nth_element(clocks.begin(), clocks.begin() + clocks.size() / 2, clocks.end());
    out->singleMHz = clocks[clocks.size() / 2];

    volatile long stop = 0;
    std::vector<Worker> workers;
    for (const Core& c : t.cores) {
        for (uint64_t rest = c.mask; rest; rest &= rest - 1) {
            Worker w = Worker();
            w.stop = &stop;
            w.affinity.Group = c.group;
            w.affinity.Mask = rest & (~rest + 1);
            w.sink = sink;
            workers.push_back(w);
        }
    }
    std::vector<HANDLE> threads;
    for (Worker& w : workers)
        if (HANDLE h = CreateThread(NULL, 0, work, &w, 0, NULL)) threads.push_back(h);
    start = nowSeconds();
    while (!*cancel && (elapsed = nowSeconds() - start) < kRunMs / 1000.0) {
        progress(0.5 + elapsed * 1000 / kRunMs / 2);
        Sleep(100);
    }
    InterlockedExchange(&stop, 1);
    for (HANDLE h : threads) {
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    }
    out->multi = 0;
    for (const Worker& w : workers) out->multi += w.unitsPerSecond;
    out->threads = (int)threads.size();
    return !*cancel;
}

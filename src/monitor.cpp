#include "monitor.h"

#include <algorithm>

Monitor::Monitor(const Machine& machine, HWND window, UINT message)
    : machine_(machine), window_(window), message_(message), data_(), quit_(0), paused_(0),
      benchWanted_(0) {
    InitializeSRWLock(&lock_);
    wake_ = CreateEventW(NULL, FALSE, FALSE, NULL);
    thread_ = CreateThread(NULL, 0, entry, this, 0, NULL);
}

Monitor::~Monitor() {
    InterlockedExchange(&quit_, 1);
    SetEvent(wake_);
    WaitForSingleObject(thread_, INFINITE);
    CloseHandle(thread_);
    CloseHandle(wake_);
}

LiveData Monitor::snapshot() {
    AcquireSRWLockShared(&lock_);
    LiveData copy = data_;
    ReleaseSRWLockShared(&lock_);
    return copy;
}

void Monitor::startBench() {
    AcquireSRWLockExclusive(&lock_);
    bool start = !data_.benchRunning;
    if (start) {
        data_.benchRunning = true;
        data_.benchProgress = 0;
    }
    ReleaseSRWLockExclusive(&lock_);
    if (!start) return;
    InterlockedExchange(&benchWanted_, 1);
    SetEvent(wake_);
}

void Monitor::setPaused(bool paused) {
    InterlockedExchange(&paused_, paused);
    if (!paused) SetEvent(wake_);
}

DWORD WINAPI Monitor::entry(void* self) {
    ((Monitor*)self)->run();
    return 0;
}

void Monitor::run() {
    while (!quit_) {
        if (InterlockedExchange(&benchWanted_, 0)) bench();
        if (quit_) return;
        if (!paused_) sample();
        WaitForSingleObject(wake_, 1000);
    }
}

void Monitor::sample() {
    double tsc = tsc_.mhz();
    std::vector<double> clocks;
    for (const Core& c : machine_.topology.cores) clocks.push_back(measureCore(c, tsc));
    std::vector<GpuLive> gpus;
    for (const Gpu& g : machine_.gpus) gpus.push_back(readGpuLive(g));
    MEMORYSTATUSEX mem;
    mem.dwLength = sizeof mem;
    GlobalMemoryStatusEx(&mem);

    AcquireSRWLockExclusive(&lock_);
    data_.tscMHz = tsc;
    data_.coreMHz = clocks;
    data_.gpus = gpus;
    data_.freeRam = mem.ullAvailPhys;
    std::vector<Reading>& h = data_.history;
    ULONGLONG now = GetTickCount64();
    if (!clocks.empty()) h.push_back(Reading{now, *std::max_element(clocks.begin(), clocks.end())});
    while (!h.empty() && now - h[0].at > (ULONGLONG)kHistoryMs) h.erase(h.begin());
    ReleaseSRWLockExclusive(&lock_);
    notify();
}

void Monitor::bench() {
    BenchResult result = BenchResult();
    bool done = runBench(machine_.topology, tsc_.mhz(),
                         [this](double p) {
                             AcquireSRWLockExclusive(&lock_);
                             data_.benchProgress = p;
                             ReleaseSRWLockExclusive(&lock_);
                             notify();
                         },
                         &quit_, &result);
    AcquireSRWLockExclusive(&lock_);
    data_.benchRunning = false;
    if (done) {
        data_.benchDone = true;
        data_.bench = result;
    }
    ReleaseSRWLockExclusive(&lock_);
    notify();
}

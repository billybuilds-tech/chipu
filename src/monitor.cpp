#include "monitor.h"

#include <algorithm>

Monitor::Monitor(const Machine& machine, HWND window, UINT message)
    : machine_(machine), window_(window), message_(message), pawnIo_(machine.cpu), drivesReadAt_(0), data_(),
      quit_(0), paused_(0), benchWanted_(0) {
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
        data_.benchCore = -1;
    }
    ReleaseSRWLockExclusive(&lock_);
    if (!start) return;
    InterlockedExchange(&benchWanted_, 1);
    SetEvent(wake_);
}

void Monitor::setPaused(bool paused) {
    if (InterlockedExchange(&paused_, paused) && !paused) SetEvent(wake_);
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
    Sensed processor = sensors_.read();
    DriverReading driver = pawnIo_.read(machine_.topology);
    if (driver.celsius > 0) processor.celsius = driver.celsius;
    std::vector<BatteryLive> batteries;
    for (const Battery& b : machine_.batteries) batteries.push_back(readBatteryLive(b));

    // Drives warm up slowly. A hard disk is asked only once, because asking may
    // keep it from spinning down.
    ULONGLONG now = GetTickCount64();
    const bool first = !drivesReadAt_;
    std::vector<DriveHealth> drives = data_.drives;  // only this thread writes it
    if (first || now - drivesReadAt_ > 10000) {
        drives.resize(machine_.drives.size());
        for (size_t i = 0; i < drives.size(); i++)
            if (first || !machine_.drives[i].hardDisk) drives[i] = readDriveHealth(machine_.drives[i]);
        drivesReadAt_ = now;
    }

    AcquireSRWLockExclusive(&lock_);
    data_.tscMHz = tsc;
    data_.coreMHz = clocks;
    if (data_.lowest.empty()) data_.lowest = data_.highest = clocks;
    for (size_t i = 0; i < clocks.size(); i++) {
        data_.lowest[i] = std::min(data_.lowest[i], clocks[i]);
        data_.highest[i] = std::max(data_.highest[i], clocks[i]);
    }
    data_.processor = processor;
    data_.driver = driver;
    data_.gpus = gpus;
    data_.drives = drives;
    data_.batteries = batteries;
    data_.freeRam = mem.ullAvailPhys;
    std::vector<Reading>& h = data_.history;
    if (!clocks.empty())
        h.push_back(Reading{now, *std::max_element(clocks.begin(), clocks.end()), processor.celsius,
                            processor.watts});
    while (!h.empty() && now - h[0].at > (ULONGLONG)kHistoryMs) h.erase(h.begin());
    ReleaseSRWLockExclusive(&lock_);
    notify();
}

static int currentCore(const Topology& t) {
    PROCESSOR_NUMBER at;
    GetCurrentProcessorNumberEx(&at);
    for (size_t i = 0; i < t.cores.size(); i++)
        if (t.cores[i].group == at.Group && (t.cores[i].mask >> at.Number & 1)) return (int)i;
    return -1;
}

void Monitor::bench() {
    BenchResult result = BenchResult();
    bool done = runBench(machine_.topology, tsc_.mhz(),
                         [this](double p) {
                             // The one-thread half runs on this very thread.
                             int core = p < 0.5 ? currentCore(machine_.topology) : -1;
                             AcquireSRWLockExclusive(&lock_);
                             data_.benchProgress = p;
                             data_.benchCore = core;
                             ReleaseSRWLockExclusive(&lock_);
                             notify();
                         },
                         &quit_, &result);
    AcquireSRWLockExclusive(&lock_);
    data_.benchRunning = false;
    if (done) data_.runs.push_back(result);
    ReleaseSRWLockExclusive(&lock_);
    notify();
}

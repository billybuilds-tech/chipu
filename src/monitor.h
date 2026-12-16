// Samples the live values once a second on a background thread.
#pragma once
#include <windows.h>

#include <vector>

#include "battery.h"
#include "bench.h"
#include "machine.h"
#include "pawnio.h"
#include "sensors.h"
#include "storage.h"

struct Reading {
    ULONGLONG at;  // milliseconds, from GetTickCount64
    double mhz, celsius, watts;  // the last two are 0 when not reported
};

struct LiveData {
    std::vector<double> coreMHz, lowest, highest;  // per core; the last two since startup
    std::vector<Reading> history;  // over the last minute, newest last; the clock is the fastest core
    double tscMHz;
    Sensed processor;
    DriverReading driver;
    std::vector<GpuLive> gpus;
    std::vector<DriveHealth> drives;     // in the order of Machine::drives
    std::vector<BatteryLive> batteries;  // in the order of Machine::batteries
    unsigned long long freeRam;
    bool benchRunning;
    double benchProgress;
    int benchCore;                  // core the one-thread run is on right now, or -1
    std::vector<BenchResult> runs;  // newest last
};

class Monitor {
public:
    static const int kHistoryMs = 60000;

    Monitor(const Machine& machine, HWND window, UINT message);
    ~Monitor();
    LiveData snapshot();
    void startBench();
    bool driverReady() const { return pawnIo_.ready(); }
    void setPaused(bool paused);  // a minimized window has no use for samples

private:
    static DWORD WINAPI entry(void* self);
    void run();
    void sample();
    void bench();
    void notify() { PostMessageW(window_, message_, 0, 0); }

    const Machine& machine_;
    HWND window_;
    UINT message_;
    TscClock tsc_;
    Sensors sensors_;
    PawnIo pawnIo_;
    ULONGLONG drivesReadAt_;
    SRWLOCK lock_;
    LiveData data_;
    HANDLE wake_, thread_;
    volatile long quit_, paused_, benchWanted_;
};

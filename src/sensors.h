// Temperature and power of the processor, as Windows itself reports them to its
// performance counters. Not every computer fills these in.
#pragma once
#include <windows.h>

#include <string>

struct Sensed {  // 0 when the computer does not report it
    double celsius, watts;
};

// Some firmware stops updating its thermal zone. The test laptop went on saying
// 85 °C, idle and at full load, while its processor was at 44 °C. So a temperature
// counts only while it keeps changing.
class MovingOnly {
public:
    static const int kStillMs = 120000;

    MovingOnly() : last_(0), changedAt_(0) {}
    double pass(double value, ULONGLONG now);  // the value, or 0 while it stands still

private:
    double last_;
    ULONGLONG changedAt_;  // 0 until the first change
};

class Sensors {
public:
    Sensors();
    ~Sensors();
    Sensed read();

private:
    Sensors(const Sensors&);
    void operator=(const Sensors&);

    HANDLE query_, zones_, meters_;
    ULONGLONG readAt_;
    MovingOnly temperature_;
};

// Firmware names its thermal zones freely, so only a zone that says it is the
// processor counts: "\_TZ.CPUZ" does, "\_TZ.TZ00" may be anything.
bool isProcessorZone(const std::string& name);
bool isPackageMeter(const std::string& name);  // "RAPL_Package0_PKG"

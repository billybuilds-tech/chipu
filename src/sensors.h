// Temperature and power of the processor, as Windows itself reports them to its
// performance counters. Not every computer fills these in.
#pragma once
#include <windows.h>

#include <string>

struct Sensed {  // 0 when the computer does not report it
    double celsius, watts;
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
};

// Firmware names its thermal zones freely, so only a zone that says it is the
// processor counts: "\_TZ.CPUZ" does, "\_TZ.TZ00" may be anything.
bool isProcessorZone(const std::string& name);
bool isPackageMeter(const std::string& name);  // "RAPL_Package0_PKG"

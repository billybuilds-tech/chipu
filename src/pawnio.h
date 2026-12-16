// Reads processor registers through PawnIO, a signed kernel driver that the user
// installs from pawnio.eu. chipu runs without it and then leaves these values out.
#pragma once
#include <windows.h>

#include "identity.h"
#include "registers.h"
#include "topology.h"

struct DriverReading {
    bool ready;       // false when the driver is not in use
    bool needsAdmin;  // it is installed, but chipu may not use it
    // The highest among the cores now, and since the start. 0 when not reported.
    double coreVolts, highestVolts;
    double celsius;  // from the processor itself, or 0 when not reported
    Timings memory;  // now
    Timings full;    // at the highest speed since the start
};

class PawnIo {
public:
    explicit PawnIo(const CpuIdentity& cpu);
    ~PawnIo();

    // The first call takes half a second, see readUnderLoad.
    DriverReading read(const Topology& topology);
    bool ready() const { return cpu_ || memory_; }

    static bool supports(const CpuIdentity& cpu);
    static bool installed();
    static bool elevated();  // the driver answers only to administrators

private:
    PawnIo(const PawnIo&);
    void operator=(const PawnIo&);

    HANDLE load(const wchar_t* module);
    bool ask(HANDLE module, const char* function, uint64_t in, uint64_t* out);
    Timings readMemory();
    double readVolts(const Topology& topology);
    void readUnderLoad(const Topology& topology);

    typedef HRESULT(WINAPI* Open)(HANDLE*);
    typedef HRESULT(WINAPI* Load)(HANDLE, const UCHAR*, SIZE_T);
    typedef HRESULT(WINAPI* Execute)(HANDLE, const char*, const ULONG64*, SIZE_T, ULONG64*, SIZE_T, SIZE_T*);
    typedef HRESULT(WINAPI* Close)(HANDLE);

    HMODULE library_;
    Open open_;
    Load load_;
    Execute execute_;
    Close close_;
    uint32_t voltage_;
    Controller controller_;
    HANDLE cpu_, memory_;  // one loaded module each; the same one on AMD
    HANDLE pciLock_;
    bool amd_, supported_, elevated_, started_;
    double highestVolts_;
    Timings full_;
};

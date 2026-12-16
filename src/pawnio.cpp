#include "pawnio.h"

#include <shlobj.h>

#include <algorithm>
#include <string>

// Both paths can be changed only by an administrator. That matters, because the
// library is loaded into a program that runs with administrator rights.
static std::wstring libraryPath() {
    wchar_t folder[MAX_PATH] = L"";
    DWORD size = sizeof folder;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PawnIO",
                     L"InstallLocation", RRF_RT_REG_SZ, NULL, folder, &size) != ERROR_SUCCESS ||
        !folder[0]) {
        if (FAILED(SHGetFolderPathW(NULL, CSIDL_PROGRAM_FILES, NULL, 0, folder))) return L"";
        lstrcatW(folder, L"\\PawnIO");
    }
    std::wstring path = folder;
    if (path[path.size() - 1] != L'\\') path += L'\\';
    return path + L"PawnIOLib.dll";
}

bool PawnIo::installed() { return GetFileAttributesW(libraryPath().c_str()) != INVALID_FILE_ATTRIBUTES; }

bool PawnIo::elevated() {
    HANDLE token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION e = {0};
    DWORD size = sizeof e;
    bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof e, &size) && e.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

bool PawnIo::supports(const CpuIdentity& cpu) {
    return voltageRegister(cpu.signature, cpu.vendor) ||
           memoryController(cpu.signature, cpu.vendor) != Controller::kUnknown;
}

PawnIo::PawnIo(const CpuIdentity& cpu)
    : library_(NULL), open_(NULL), load_(NULL), execute_(NULL), close_(NULL),
      voltage_(voltageRegister(cpu.signature, cpu.vendor)),
      controller_(memoryController(cpu.signature, cpu.vendor)), cpu_(NULL), memory_(NULL), pciLock_(NULL),
      amd_(cpu.vendor == "AuthenticAMD"), supported_(supports(cpu)), elevated_(elevated()), started_(false),
      highestVolts_(0), full_() {
    if (!supported_ || !elevated_ || !installed()) return;
    library_ = LoadLibraryExW(libraryPath().c_str(), NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!library_) return;
    open_ = (Open)(void*)GetProcAddress(library_, "pawnio_open");
    load_ = (Load)(void*)GetProcAddress(library_, "pawnio_load");
    execute_ = (Execute)(void*)GetProcAddress(library_, "pawnio_execute");
    close_ = (Close)(void*)GetProcAddress(library_, "pawnio_close");
    if (!open_ || !load_ || !execute_ || !close_) return;

    if (amd_) {
        // Reaching the memory controller takes two steps, and every hardware
        // monitor takes this lock so that another one cannot come in between.
        pciLock_ = CreateMutexW(NULL, FALSE, L"Global\\Access_PCI");
        if (!pciLock_) pciLock_ = OpenMutexW(SYNCHRONIZE, FALSE, L"Global\\Access_PCI");
        cpu_ = memory_ = load(L"AMDFAMILY17");
    } else {
        if (voltage_) cpu_ = load(L"INTELMSR");
        if (controller_ != Controller::kUnknown) memory_ = load(L"INTELMCHBAR");
    }
}

PawnIo::~PawnIo() {
    if (cpu_) close_(cpu_);
    if (memory_ && memory_ != cpu_) close_(memory_);
    if (pciLock_) CloseHandle(pciLock_);
    if (library_) FreeLibrary(library_);
}

// The modules are signed by the makers of PawnIO, and the driver runs no others.
HANDLE PawnIo::load(const wchar_t* module) {
    HRSRC found = FindResourceW(NULL, module, MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    const void* code = found ? LockResource(LoadResource(NULL, found)) : NULL;
    HANDLE h = NULL;
    if (!code || FAILED(open_(&h))) return NULL;
    if (SUCCEEDED(load_(h, (const UCHAR*)code, SizeofResource(NULL, found)))) return h;
    close_(h);
    return NULL;
}

bool PawnIo::ask(HANDLE module, const char* function, uint64_t in, uint64_t* out) {
    ULONG64 question = in, answer = 0;
    SIZE_T count = 0;
    if (!module || FAILED(execute_(module, function, &question, 1, &answer, 1, &count)) || count != 1)
        return false;
    *out = answer;
    return true;
}

Timings PawnIo::readMemory() {
    if (!memory_) return Timings();
    if (amd_) {
        if (!pciLock_) return Timings();
        DWORD got = WaitForSingleObject(pciLock_, 500);
        if (got != WAIT_OBJECT_0 && got != WAIT_ABANDONED) return Timings();
    }
    Timings t = readTimings(controller_, [this](uint32_t offset, uint32_t* value) {
        uint64_t v;
        if (!ask(memory_, amd_ ? "ioctl_read_smn" : "ioctl_read_dword", offset, &v)) return false;
        *value = (uint32_t)v;
        return true;
    });
    if (amd_) ReleaseMutex(pciLock_);
    return t;
}

double PawnIo::readVolts(const Topology& topology) {
    double highest = 0;
    if (!voltage_) return 0;
    for (const Core& c : topology.cores) {
        PinnedTo core(c);  // a core reads only its own register
        uint64_t v;
        if (core.ok() && ask(cpu_, "ioctl_read_msr", voltage_, &v))
            highest = std::max(highest, coreVolts(voltage_, v));
    }
    return highest;
}

namespace {

// Two threads that write through more memory than the caches hold.
class MemoryLoad {
public:
    MemoryLoad() : stop_(0) {
        for (Half& h : halves_) {
            h.stop = &stop_;
            h.buffer = VirtualAlloc(NULL, kBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            h.thread = h.buffer ? CreateThread(NULL, 0, fill, &h, 0, NULL) : NULL;
        }
    }
    ~MemoryLoad() {
        InterlockedExchange(&stop_, 1);
        for (Half& h : halves_) {
            if (h.thread) {
                WaitForSingleObject(h.thread, INFINITE);
                CloseHandle(h.thread);
            }
            if (h.buffer) VirtualFree(h.buffer, 0, MEM_RELEASE);
        }
    }

private:
    MemoryLoad(const MemoryLoad&);
    void operator=(const MemoryLoad&);

    static const SIZE_T kBytes = 64 << 20;
    struct Half {
        volatile long* stop;
        void* buffer;
        HANDLE thread;
    };
    static DWORD WINAPI fill(void* arg) {
        Half* h = (Half*)arg;
        for (int i = 0; !*h->stop; i++) FillMemory(h->buffer, kBytes, (BYTE)i);
        return 0;
    }

    volatile long stop_;
    Half halves_[2];
};

}  // namespace

// An idle laptop slows its memory down and uses other timings than the ones its
// modules are sold with. Half a second of work brings out the full speed.
void PawnIo::readUnderLoad(const Topology& topology) {
    MemoryLoad load;
    for (ULONGLONG start = GetTickCount64(); GetTickCount64() - start < 500; Sleep(20)) {
        Timings t = readMemory();
        if (t.cl && t.mts >= full_.mts) full_ = t;
        highestVolts_ = std::max(highestVolts_, readVolts(topology));
    }
}

DriverReading PawnIo::read(const Topology& topology) {
    DriverReading r = DriverReading();
    r.ready = ready();
    r.needsAdmin = supported_ && !elevated_ && installed();
    if (!r.ready) return r;
    if (!started_) readUnderLoad(topology);
    started_ = true;

    r.coreVolts = readVolts(topology);
    r.highestVolts = highestVolts_ = std::max(highestVolts_, r.coreVolts);
    uint64_t heat, limit;
    if (!amd_ && voltage_ && ask(cpu_, "ioctl_read_msr", kIntelPackageHeat, &heat) &&
        ask(cpu_, "ioctl_read_msr", kIntelHeatLimit, &limit))
        r.celsius = packageCelsius(heat, limit);
    // On AMD this reading needs the lock of other monitors, so once is enough.
    r.memory = amd_ ? full_ : readMemory();
    if (r.memory.mts > full_.mts) full_ = r.memory;
    r.full = full_;
    return r;
}

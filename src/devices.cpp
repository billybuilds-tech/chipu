#include "devices.h"

#include <windows.h>
#include <setupapi.h>
#include <dxgi.h>

#include <cstdio>
#include <cstring>

#include "text.h"

// Hidden by older MinGW headers unless the build targets Windows 8.
extern "C" HRESULT WINAPI CreateDXGIFactory1(REFIID riid, void** factory);

namespace {

// Same layout as DEVPROPKEY. Older MinGW headers lack the PCI keys and
// SetupDiGetDevicePropertyW, so both are declared here.
struct PropKey {
    GUID fmtid;
    ULONG pid;
};
const GUID kPciProps = {0x3ab22e31, 0x8264, 0x4b4e, {0x9a, 0xf5, 0xa8, 0xd2, 0xd8, 0xe3, 0x3e, 0x62}};
enum { kBaseClass = 3, kSubClass = 4, kLinkSpeed = 9, kLinkWidth = 10, kMaxSpeed = 11, kMaxWidth = 12 };

typedef BOOL(WINAPI* GetPropertyFn)(HDEVINFO, PSP_DEVINFO_DATA, const PropKey*, ULONG*, PBYTE,
                                    DWORD, PDWORD, DWORD);

uint32_t pciProperty(HDEVINFO set, SP_DEVINFO_DATA* dev, ULONG pid) {
    static GetPropertyFn get =
        (GetPropertyFn)GetProcAddress(GetModuleHandleW(L"setupapi.dll"), "SetupDiGetDevicePropertyW");
    PropKey key = {kPciProps, pid};
    ULONG type = 0;
    uint32_t value = 0;
    if (!get || !get(set, dev, &key, &type, (PBYTE)&value, sizeof value, NULL, 0)) return 0;
    return value;
}

std::string registryText(HDEVINFO set, SP_DEVINFO_DATA* dev, DWORD prop) {
    wchar_t buf[512] = {0};
    if (!SetupDiGetDeviceRegistryPropertyW(set, dev, prop, NULL, (PBYTE)buf, sizeof buf - 2, NULL))
        return "";
    return trim(narrow(buf));
}

uint32_t registryNumber(HDEVINFO set, SP_DEVINFO_DATA* dev, DWORD prop) {
    DWORD v = 0;
    SetupDiGetDeviceRegistryPropertyW(set, dev, prop, NULL, (PBYTE)&v, sizeof v, NULL);
    return v;
}

}  // namespace

std::vector<PciDevice> readPciDevices() {
    std::vector<PciDevice> out;
    HDEVINFO set = SetupDiGetClassDevsW(NULL, L"PCI", NULL, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) return out;
    SP_DEVINFO_DATA dev;
    dev.cbSize = sizeof dev;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); i++) {
        wchar_t id[256] = {0};
        PciDevice d;
        memset(&d.vendor, 0, sizeof(PciDevice) - offsetof(PciDevice, vendor));
        if (!SetupDiGetDeviceInstanceIdW(set, &dev, id, 255, NULL)) continue;
        unsigned ven, device;
        if (swscanf(id, L"PCI\\VEN_%4x&DEV_%4x", &ven, &device) != 2) continue;
        d.vendor = ven;
        d.device = device;
        d.name = registryText(set, &dev, SPDRP_FRIENDLYNAME);
        if (d.name.empty()) d.name = registryText(set, &dev, SPDRP_DEVICEDESC);
        uint32_t address = registryNumber(set, &dev, SPDRP_ADDRESS);
        d.bus = registryNumber(set, &dev, SPDRP_BUSNUMBER);
        d.slot = address >> 16;
        d.function = address & 0xFFFF;
        d.classCode = pciProperty(set, &dev, kBaseClass) << 8 | pciProperty(set, &dev, kSubClass);
        d.linkGen = pciProperty(set, &dev, kLinkSpeed);
        d.linkWidth = pciProperty(set, &dev, kLinkWidth);
        d.maxLinkGen = pciProperty(set, &dev, kMaxSpeed);
        d.maxLinkWidth = pciProperty(set, &dev, kMaxWidth);
        out.push_back(d);
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}

std::string linkText(int gen, int width) {
    if (!gen || !width) return "";
    return format("PCIe %d.0 x%d", gen, width);
}

std::string pciVendorName(uint32_t v) {
    switch (v) {
        case 0x8086: return "Intel";
        case 0x1002: case 0x1022: return "AMD";
        case 0x10DE: return "NVIDIA";
        case 0x5143: return "Qualcomm";
        case 0x1414: return "Microsoft";
        default: return "";
    }
}

std::vector<Gpu> readGpus() {
    std::vector<Gpu> out;
    IDXGIFactory1* factory = NULL;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&factory))) return out;
    IDXGIAdapter1* adapter = NULL;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(adapter->GetDesc1(&d)) && !(d.Flags & 2 /* software */)) {
            Gpu g;
            g.name = trim(narrow(d.Description));
            g.vendor = d.VendorId;
            g.device = d.DeviceId;
            g.subsystem = d.SubSysId;
            g.revision = d.Revision;
            g.dedicatedBytes = d.DedicatedVideoMemory;
            g.sharedBytes = d.SharedSystemMemory;
            g.luidLow = d.AdapterLuid.LowPart;
            g.luidHigh = d.AdapterLuid.HighPart;
            LARGE_INTEGER v;
            if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &v)))
                g.driverVersion = format("%d.%d.%d.%d", HIWORD(v.HighPart), LOWORD(v.HighPart),
                                         HIWORD(v.LowPart), LOWORD(v.LowPart));
            out.push_back(g);
        }
        adapter->Release();
    }
    factory->Release();
    return out;
}

// Task Manager reads GPU sensors through these gdi32 calls. Microsoft documents
// them in d3dkmthk.h, which ships with the driver kit, so the parts used here
// are declared by hand.
namespace {

struct OpenAdapterFromLuid {
    LUID luid;
    UINT adapter;
};
struct QueryAdapterInfo {
    UINT adapter;
    UINT type;
    void* data;
    UINT size;
};
struct NodePerf {
    UINT32 node, physicalAdapter;
    ULONGLONG hz, maxHz, maxHzOverclocked;
    ULONG millivolts, maxMillivolts, maxMillivoltsOverclocked;
    ULONGLONG maxTransitionLatency;
};
struct AdapterPerf {
    UINT32 physicalAdapter;
    ULONGLONG memoryHz, maxMemoryHz, maxMemoryHzOverclocked, memoryBandwidth, pcieBandwidth;
    ULONG fanRpm, powerTenthPercent, temperatureDeciC;
    UCHAR powerStateOverride;
};
enum { kNodePerf = 61, kAdapterPerf = 62 };

typedef LONG(WINAPI* KmtFn)(void*);

KmtFn kmt(const char* name) {
    return (KmtFn)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), name);
}

}  // namespace

GpuLive readGpuLive(const Gpu& gpu) {
    GpuLive live;
    memset(&live, 0, sizeof live);
    static KmtFn open = kmt("D3DKMTOpenAdapterFromLuid");
    static KmtFn query = kmt("D3DKMTQueryAdapterInfo");
    static KmtFn close = kmt("D3DKMTCloseAdapter");
    if (!open || !query || !close) return live;

    OpenAdapterFromLuid o;
    o.luid.LowPart = gpu.luidLow;
    o.luid.HighPart = gpu.luidHigh;
    o.adapter = 0;
    if (open(&o) != 0) return live;

    NodePerf node;
    memset(&node, 0, sizeof node);
    QueryAdapterInfo q = {o.adapter, kNodePerf, &node, sizeof node};
    if (query(&q) == 0) {
        live.coreMHz = node.hz / 1e6;
        live.coreMaxMHz = node.maxHz / 1e6;
    }
    AdapterPerf perf;
    memset(&perf, 0, sizeof perf);
    q.type = kAdapterPerf;
    q.data = &perf;
    q.size = sizeof perf;
    if (query(&q) == 0) {
        live.memoryMHz = perf.memoryHz / 1e6;
        live.temperatureC = perf.temperatureDeciC / 10.0;
        live.fanRpm = perf.fanRpm;
    }
    UINT handle = o.adapter;
    close(&handle);
    return live;
}

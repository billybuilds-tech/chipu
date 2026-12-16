#include "battery.h"

#include <windows.h>
#include <setupapi.h>
#include <winioctl.h>
#include <poclass.h>

#include <algorithm>
#include <cstring>

#include "text.h"

namespace {

const GUID kBatteryClass = {0x72631e54, 0x78a4, 0x11d0, {0xbc, 0xf7, 0x00, 0xaa, 0x00, 0xb7, 0xb3, 0x2a}};
const DWORD kUnknown = 0xFFFFFFFF;
const ULONG kIsSystemBattery = 0x80000000, kIsRelative = 0x40000000, kIsShortTerm = 0x20000000;
const ULONG kOnLine = 1, kDischarging = 2, kCharging = 4;

struct Query {  // BATTERY_QUERY_INFORMATION
    ULONG tag;
    ULONG level;
    LONG atRate;
};

class Device {
public:
    explicit Device(const std::wstring& path)
        : tag_(0), h_(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL)) {
        DWORD wait = 0, got = 0;
        if (h_ != INVALID_HANDLE_VALUE &&
            !DeviceIoControl(h_, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof wait, &tag_, sizeof tag_, &got, NULL))
            tag_ = 0;  // an empty battery bay
    }
    ~Device() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
    }
    bool ok() const { return tag_ != 0; }
    DWORD info(ULONG level, void* out, DWORD size) const {
        Query q = {tag_, level, 0};
        DWORD got = 0;
        return DeviceIoControl(h_, IOCTL_BATTERY_QUERY_INFORMATION, &q, sizeof q, out, size, &got, NULL)
                   ? got
                   : 0;
    }
    std::string text(ULONG level) const {
        wchar_t s[128] = {0};
        return info(level, s, sizeof s - sizeof(wchar_t)) ? trim(narrow(s)) : "";
    }
    bool status(BATTERY_STATUS* out) const {
        BATTERY_WAIT_STATUS wait;
        memset(&wait, 0, sizeof wait);
        wait.BatteryTag = tag_;
        DWORD got = 0;
        return DeviceIoControl(h_, IOCTL_BATTERY_QUERY_STATUS, &wait, sizeof wait, out, sizeof *out, &got,
                               NULL) != 0;
    }

private:
    Device(const Device&);
    void operator=(const Device&);
    ULONG tag_;
    HANDLE h_;
};

}  // namespace

double Battery::health() const {
    return designedMWh && fullMWh ? std::min(1.0, double(fullMWh) / designedMWh) : 0;
}

std::string chemistryName(const std::string& code) {
    const char* known[][2] = {{"LION", "Lithium ion"},      {"LI-I", "Lithium ion"}, {"LIP", "Lithium polymer"},
                              {"LIPO", "Lithium polymer"},  {"LIPOLY", "Lithium polymer"},
                              {"NIMH", "Nickel metal hydride"}, {"NICD", "Nickel cadmium"},
                              {"PBAC", "Lead acid"}};
    std::string upper = trim(code);
    for (char& c : upper) c = (char)toupper((unsigned char)c);
    for (const auto& k : known)
        if (upper == k[0]) return k[1];
    return trim(code);
}

std::vector<Battery> readBatteries() {
    std::vector<Battery> out;
    HDEVINFO set = SetupDiGetClassDevsW(&kBatteryClass, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return out;
    for (DWORD i = 0; i < 16; i++) {
        SP_DEVICE_INTERFACE_DATA at;
        at.cbSize = sizeof at;
        if (!SetupDiEnumDeviceInterfaces(set, NULL, &kBatteryClass, i, &at)) break;
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &at, NULL, 0, &size, NULL);
        if (!size) continue;
        std::vector<BYTE> raw(size);
        SP_DEVICE_INTERFACE_DETAIL_DATA_W* detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)raw.data();
        detail->cbSize = sizeof *detail;
        if (!SetupDiGetDeviceInterfaceDetailW(set, &at, detail, size, NULL, NULL)) continue;

        Device d(detail->DevicePath);
        BATTERY_INFORMATION info;
        memset(&info, 0, sizeof info);
        if (!d.ok() || !d.info(BatteryInformation, &info, sizeof info)) continue;
        // A UPS is a battery to Windows too, but not a part of the computer.
        if (!(info.Capabilities & kIsSystemBattery) || (info.Capabilities & kIsShortTerm)) continue;
        Battery b;
        b.path = detail->DevicePath;
        b.name = d.text(BatteryDeviceName);
        b.maker = d.text(BatteryManufactureName);
        b.chemistry = chemistryName(std::string((const char*)info.Chemistry, strnlen((const char*)info.Chemistry, 4)));
        bool relative = (info.Capabilities & kIsRelative) != 0;  // counts in percent, not in mWh
        b.designedMWh = relative || info.DesignedCapacity == kUnknown ? 0 : info.DesignedCapacity;
        b.fullMWh = relative || info.FullChargedCapacity == kUnknown ? 0 : info.FullChargedCapacity;
        b.cycles = info.CycleCount == kUnknown ? 0 : info.CycleCount;
        out.push_back(b);
    }
    SetupDiDestroyDeviceInfoList(set);
    return out;
}

BatteryLive readBatteryLive(const Battery& battery) {
    BatteryLive out = BatteryLive();
    Device d(battery.path);
    BATTERY_STATUS s;
    memset(&s, 0, sizeof s);
    BATTERY_INFORMATION info;
    memset(&info, 0, sizeof info);
    if (!d.ok() || !d.status(&s) || !d.info(BatteryInformation, &info, sizeof info)) return out;
    out.known = true;
    out.pluggedIn = (s.PowerState & kOnLine) != 0;
    out.charging = (s.PowerState & kCharging) != 0;
    out.discharging = (s.PowerState & kDischarging) != 0;
    if (s.Capacity != kUnknown && info.FullChargedCapacity && info.FullChargedCapacity != kUnknown) {
        out.charge = std::min(1.0, double(s.Capacity) / info.FullChargedCapacity);
        if (battery.fullMWh) out.remainingWh = s.Capacity / 1000.0;
    }
    if (s.Voltage != kUnknown) out.volts = s.Voltage / 1000.0;
    if (battery.fullMWh && s.Rate != (LONG)0x80000000) out.watts = std::abs((double)s.Rate) / 1000;
    ULONG seconds = 0;
    if (out.discharging && d.info(BatteryEstimatedTime, &seconds, sizeof seconds) && seconds != kUnknown)
        out.minutesLeft = int(seconds / 60);
    return out;
}

std::string batteryState(const BatteryLive& live) {
    if (!live.known) return "Not reported";
    if (live.charging) return "Charging";
    if (live.discharging) {
        int m = live.minutesLeft;
        if (m <= 0) return "Discharging";
        return m < 60 ? format("Discharging, %d min left", m)
                      : format("Discharging, %d h %d min left", m / 60, m % 60);
    }
    if (live.pluggedIn) return live.charge > 0.995 ? "Full, on the charger" : "On the charger, not charging";
    return "Idle";
}

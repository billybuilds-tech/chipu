#include "storage.h"

#include <windows.h>
#include <winioctl.h>

#include <cstdio>
#include <cstring>

#include "text.h"

namespace {

// Newer than the GCC 4.9 headers.
enum { kDevice = 0, kSeekPenalty = 7, kProtocolData = 50, kTemperature = 52, kManagement = 56 };
const int kBusNvme = 17;

struct PropertyQuery {
    DWORD id, type;
};

struct ProtocolData {
    DWORD protocol, dataType, request, subRequest, offset, length, fixed, sub2, sub3, sub4;
};

struct NvmeLogQuery {
    PropertyQuery query;
    ProtocolData data;
    BYTE log[512];
};

class Handle {
public:
    // No access rights are asked for. That is enough to query a drive and works
    // without administrator rights.
    explicit Handle(const std::wstring& path)
        : h_(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0,
                         NULL)) {}
    ~Handle() {
        if (ok()) CloseHandle(h_);
    }
    bool ok() const { return h_ != INVALID_HANDLE_VALUE; }
    DWORD control(DWORD code, void* in, DWORD inSize, void* out, DWORD outSize) const {
        DWORD got = 0;
        return DeviceIoControl(h_, code, in, inSize, out, outSize, &got, NULL) ? got : 0;
    }
    DWORD property(DWORD id, void* out, DWORD outSize) const {
        DWORD query[3] = {id, 0, 0};
        return control(IOCTL_STORAGE_QUERY_PROPERTY, query, sizeof query, out, outSize);
    }

private:
    Handle(const Handle&);
    void operator=(const Handle&);
    HANDLE h_;
};

std::wstring drivePath(int number) { return widen(format("\\\\.\\PhysicalDrive%d", number)); }

std::string textAt(const std::vector<BYTE>& raw, DWORD offset) {
    if (!offset || offset >= raw.size()) return "";
    const char* s = (const char*)&raw[offset];
    return trim(std::string(s, strnlen(s, raw.size() - offset)));
}

std::string busName(DWORD bus) {
    switch (bus) {
        case 1: return "SCSI";
        case 3: return "ATA";
        case 7: return "USB";
        case 8: return "RAID";
        case 10: return "SAS";
        case 11: return "SATA";
        case 12: return "SD card";
        case 13: return "eMMC";
        case 14: case 15: return "Virtual";
        case kBusNvme: return "NVMe";
        case 19: return "UFS";
        default: return "";
    }
}

}  // namespace

std::string Drive::kind() const {
    if (bus == "SD card") return bus;
    if (bus == "Virtual") return "Virtual disk";
    if (bus == "eMMC" || bus == "UFS") return bus + " storage";
    return trim(bus + (ssd ? " SSD" : hardDisk ? " hard disk" : " drive"));
}

double Drive::usedFraction() const {
    uint64_t total = 0, free = 0;
    for (const Volume& v : volumes) {
        total += v.total;
        free += v.free;
    }
    return total ? 1 - double(free) / total : 0;
}

std::string driveBytes(uint64_t bytes) {
    if (bytes >= 999500000000ull) {
        double tb = bytes / 1e12;
        std::string s = format(tb < 9.95 ? "%.1f" : "%.0f", tb);
        if (s.size() > 2 && s.compare(s.size() - 2, 2, ".0") == 0) s.erase(s.size() - 2);
        return s + " TB";
    }
    if (bytes >= 1000000000ull) return format("%.0f GB", bytes / 1e9);
    return format("%.0f MB", bytes / 1e6);
}

static uint64_t counter(const uint8_t* p) {  // 128 bits in the log; the upper half stays 0
    uint64_t v;
    memcpy(&v, p, sizeof v);
    return v;
}

bool decodeNvmeLog(const uint8_t* log, size_t size, DriveHealth* out) {
    if (size < 160) return false;
    int kelvin = log[1] | log[2] << 8;
    if (!kelvin && !counter(log + 112)) return false;  // an empty log
    if (kelvin > 274 && kelvin < 400) out->celsius = kelvin - 273;
    out->hasLog = true;
    out->lifeUsed = log[5];
    out->bytesRead = counter(log + 32) * 512000;  // counted in thousands of 512-byte blocks
    out->bytesWritten = counter(log + 48) * 512000;
    out->starts = counter(log + 112);
    out->hours = counter(log + 128);
    out->unsafeStops = counter(log + 144);
    if (log[0] && out->verdict != "Unhealthy") out->verdict = "Warning";
    if (out->verdict.empty()) out->verdict = "Healthy";
    return true;
}

std::vector<Volume> readVolumes(int driveNumber) {
    std::vector<Volume> out;
    DWORD present = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(present >> i & 1)) continue;
        std::string name = std::string(1, char('A' + i)) + ":";
        std::wstring root = widen(name + "\\");
        UINT type = GetDriveTypeW(root.c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;
        Handle h(widen("\\\\.\\" + name));
        STORAGE_DEVICE_NUMBER at;
        if (!h.ok() || !h.control(IOCTL_STORAGE_GET_DEVICE_NUMBER, NULL, 0, &at, sizeof at)) continue;
        if (at.DeviceType != FILE_DEVICE_DISK || (int)at.DeviceNumber != driveNumber) continue;
        Volume v = {name, "", 0, 0};
        ULARGE_INTEGER total, free;
        if (GetDiskFreeSpaceExW(root.c_str(), NULL, &total, &free)) {
            v.total = total.QuadPart;
            v.free = free.QuadPart;
        }
        wchar_t fs[32] = {0};
        if (GetVolumeInformationW(root.c_str(), NULL, 0, NULL, NULL, NULL, fs, 32)) v.fileSystem = narrow(fs);
        out.push_back(v);
    }
    return out;
}

std::vector<Drive> readDrives() {
    // An empty card reader must not raise a message box.
    DWORD mode = SetErrorMode(SEM_FAILCRITICALERRORS);
    std::vector<Drive> out;
    for (int i = 0; i < 32; i++) {
        Handle h(drivePath(i));
        if (!h.ok()) continue;
        Drive d = Drive();
        d.number = i;
        std::vector<BYTE> raw(4096);
        DWORD got = h.property(kDevice, raw.data(), (DWORD)raw.size());
        if (got < sizeof(STORAGE_DEVICE_DESCRIPTOR)) continue;
        // The descriptor also has the serial number, which is left where it is.
        const STORAGE_DEVICE_DESCRIPTOR* s = (const STORAGE_DEVICE_DESCRIPTOR*)raw.data();
        std::string vendor = textAt(raw, s->VendorIdOffset);
        d.model = textAt(raw, s->ProductIdOffset);
        if (!vendor.empty() && vendor != "ATA" && vendor != "NVMe") d.model = trim(vendor + " " + d.model);
        d.firmware = textAt(raw, s->ProductRevisionOffset);
        d.bus = busName((DWORD)s->BusType);

        union {
            DISK_GEOMETRY_EX disk;
            BYTE room[256];  // partition details follow, of no use here
        } geometry;
        if (h.control(IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &geometry, sizeof geometry))
            d.bytes = geometry.disk.DiskSize.QuadPart;
        if (!d.bytes) continue;  // a card reader without a card
        BYTE seek[12] = {0};
        bool known = h.property(kSeekPenalty, seek, sizeof seek) >= 9;
        d.ssd = known ? !seek[8] : (int)s->BusType == kBusNvme;
        d.hardDisk = known && seek[8];
        if (d.model.empty()) d.model = "Drive " + format("%d", i);
        d.volumes = readVolumes(i);
        out.push_back(d);
    }
    SetErrorMode(mode);
    return out;
}

DriveHealth readDriveHealth(const Drive& drive) {
    DriveHealth out = DriveHealth();
    Handle h(drivePath(drive.number));
    if (!h.ok()) return out;

    DWORD management[64] = {0};
    if (h.property(kManagement, management, sizeof management) >= 12) {
        const char* verdicts[] = {"", "Unhealthy", "Warning", "Healthy"};
        if (management[2] < 4) out.verdict = verdicts[management[2]];
    }
    if (drive.bus == "NVMe" || drive.bus == "RAID") {  // Intel's RAID driver hides NVMe drives
        NvmeLogQuery q;
        memset(&q, 0, sizeof q);
        q.query.id = kProtocolData;
        q.data.protocol = 3;  // NVMe
        q.data.dataType = 2;  // log page
        q.data.request = 2;   // health information
        q.data.offset = sizeof q.data;
        q.data.length = sizeof q.log;
        if (h.control(IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, &q, sizeof q) == sizeof q)
            decodeNvmeLog(q.log, sizeof q.log, &out);
    }
    // Version, size, critical, warning, count, then 16 bytes per sensor from 24 on.
    BYTE t[512] = {0};
    if (h.property(kTemperature, t, sizeof t) >= 40) {
        short warning, now;
        memcpy(&warning, t + 10, 2);
        memcpy(&now, t + 26, 2);
        if (warning > 0 && warning < 150) out.warningCelsius = warning;
        if (!out.celsius && now > 1 && now < 125) out.celsius = now;
    }
    return out;
}

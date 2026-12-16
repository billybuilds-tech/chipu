// Run with: mingw32-make test
//
// Most tests feed known or made-up data to the decoders, so they cover
// processors and firmware this machine does not have. The last group runs on the
// real hardware and compares two independent sources with each other.
#include <windows.h>
#include <winioctl.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "battery.h"
#include "bench.h"
#include "clock.h"
#include "identity.h"
#include "machine.h"
#include "sensors.h"
#include "smbios.h"
#include "storage.h"
#include "text.h"
#include "topology.h"

static int failures = 0, checks = 0;

static void report(bool ok, const char* file, int line, const std::string& what) {
    checks++;
    if (ok) return;
    failures++;
    printf("%s:%d: %s\n", file, line, what.c_str());
}

static std::string show(const std::string& v) { return "\"" + v + "\""; }
static std::string show(double v) { return format("%g", v); }

#define CHECK(cond) report((cond), __FILE__, __LINE__, "failed: " #cond)
#define EQUAL(got, want)                                                              \
    report((got) == (want), __FILE__, __LINE__,                                       \
           std::string(#got " is ") + show(got) + ", expected " + show(want))

static std::string codeName(const char* vendor, uint32_t eax, const char* brand = "") {
    return lookupCodeName(vendor, decodeSignature(eax), brand).name;
}

static void testSignature() {
    Signature s = decodeSignature(0x000806EA);  // Core i7-8650U
    EQUAL(s.family, 0x6);
    EQUAL(s.extFamily, 0x6);
    EQUAL(s.model, 0xE);
    EQUAL(s.extModel, 0x8E);
    EQUAL(s.stepping, 0xA);

    s = decodeSignature(0x00870F10);  // Ryzen 5 3600
    EQUAL(s.family, 0xF);
    EQUAL(s.extFamily, 0x17);
    EQUAL(s.extModel, 0x71);
    EQUAL(s.stepping, 0);
}

static void testCodeNames() {
    EQUAL(codeName("GenuineIntel", 0x806EA, "Intel(R) Core(TM) i7-8650U CPU @ 1.90GHz"), "Kaby Lake-R");
    EQUAL(codeName("GenuineIntel", 0x806EA, "Intel(R) Core(TM) i5-8259U CPU @ 2.30GHz"), "Coffee Lake-U");
    EQUAL(codeName("GenuineIntel", 0x306A9), "Ivy Bridge");
    EQUAL(codeName("GenuineIntel", 0x50654), "Skylake-X");
    EQUAL(codeName("GenuineIntel", 0x50657), "Cascade Lake");
    EQUAL(codeName("GenuineIntel", 0xB0671), "Raptor Lake");
    EQUAL(codeName("AuthenticAMD", 0x870F10), "Matisse");
    EQUAL(codeName("AuthenticAMD", 0xA20F12), "Vermeer");
    EQUAL(codeName("AuthenticAMD", 0xA60F12), "Raphael");
    // An unknown model must stay unknown, and so must another vendor's chip.
    EQUAL(codeName("GenuineIntel", 0xF06F0), "");
    EQUAL(codeName("SomeOtherCpu", 0x806EA), "");
}

static void testBrand() {
    EQUAL(cleanBrand("Intel(R) Core(TM) i7-8650U CPU @ 1.90GHz"), "Intel Core i7-8650U");
    EQUAL(cleanBrand("11th Gen Intel(R) Core(TM) i7-1165G7 @ 2.80GHz"), "Intel Core i7-1165G7");
    EQUAL(cleanBrand("13th Gen Intel(R) Core(TM) i9-13900K"), "Intel Core i9-13900K");
    EQUAL(cleanBrand("Intel(R) Core(TM) Ultra 7 155H"), "Intel Core Ultra 7 155H");
    EQUAL(cleanBrand("AMD Ryzen 7 5800X 8-Core Processor             "), "AMD Ryzen 7 5800X");
    EQUAL(cleanBrand("AMD Ryzen 7 5700G with Radeon Graphics         "), "AMD Ryzen 7 5700G");
    EQUAL(cleanBrand("AMD Ryzen 7 7840U w/ Radeon  780M Graphics     "), "AMD Ryzen 7 7840U");
    EQUAL(cleanBrand("AMD Ryzen Threadripper PRO 7985WX 64-Cores     "), "AMD Ryzen Threadripper PRO 7985WX");
    EQUAL(cleanBrand("Intel(R) Xeon(R) CPU           X5650  @ 2.67GHz"), "Intel Xeon X5650");
    EQUAL(cleanBrand(""), "");

    CHECK(microcodeRevision(0, 0xF6) == 0xF6);
    CHECK(microcodeRevision(0x0A101148, 0) == 0x0A101148);
    CHECK(microcodeRevision(0xFFFFFFFF, 0xFFFFFFFF) == 0);
    CHECK(microcodeRevision(0, 0xFFFFFFFF) == 0);
}

static void testFeatures() {
    FeatureRegs r;
    memset(&r, 0, sizeof r);
    CHECK(decodeFeatures(r).empty());
    r.leaf1.edx = 1u << 26;
    r.leaf1.ecx = 1u << 28;
    r.leaf7.ebx = 1u << 5;
    EQUAL(join(decodeFeatures(r), " "), "SSE2 AVX AVX2");
}

// ---- SMBIOS ----

static void put(std::vector<uint8_t>& t, uint8_t type, std::vector<uint8_t> body,
                std::vector<std::string> strings) {
    t.push_back(type);
    t.push_back(uint8_t(body.size() + 4));
    t.push_back(0);
    t.push_back(0);
    t.insert(t.end(), body.begin(), body.end());
    for (const std::string& s : strings) {
        t.insert(t.end(), s.begin(), s.end());
        t.push_back(0);
    }
    if (strings.empty()) t.push_back(0);
    t.push_back(0);
}

static void set16(std::vector<uint8_t>& body, size_t offset, uint32_t v) {
    body[offset - 4] = v & 0xFF;
    body[offset - 3] = v >> 8 & 0xFF;
}

static void set32(std::vector<uint8_t>& body, size_t offset, uint32_t v) {
    set16(body, offset, v & 0xFFFF);
    set16(body, offset + 2, v >> 16);
}

static std::vector<uint8_t> moduleBody() {  // type 17, SMBIOS 3.3 length
    std::vector<uint8_t> b(0x5C - 4, 0);
    set16(b, 0x0C, 16384);
    b[0x0E - 4] = 0x09;
    b[0x10 - 4] = 1;
    b[0x11 - 4] = 2;
    b[0x12 - 4] = 0x1A;
    set16(b, 0x15, 3200);
    b[0x17 - 4] = 3;
    b[0x1A - 4] = 4;
    b[0x1B - 4] = 2;
    set16(b, 0x20, 2933);
    set16(b, 0x26, 1200);
    return b;
}

// Puts the table right in front of a page that may not be touched, so reading a
// single byte past the end crashes the test.
static Smbios parse(const std::vector<uint8_t>& t) {
    const size_t kPage = 4096;
    static uint8_t* pages = NULL;
    if (!pages) {
        DWORD old;
        pages = (uint8_t*)VirtualAlloc(NULL, 2 * kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        VirtualProtect(pages + kPage, kPage, PAGE_NOACCESS, &old);
    }
    uint8_t* at = pages + kPage - t.size();
    if (!t.empty()) memcpy(at, t.data(), t.size());
    return parseSmbios(at, t.size(), 3, 3);
}

static void testMemoryModules() {
    std::vector<uint8_t> t;
    put(t, 17, moduleBody(), {"DIMM_A1", "BANK 0", "  Kingston ", "KHX3200C16D4/16GX"});

    std::vector<uint8_t> ddr5 = moduleBody();  // sizes and speeds past 16 bits
    set16(ddr5, 0x0C, 0x7FFF);
    set32(ddr5, 0x1C, 48 * 1024);
    ddr5[0x12 - 4] = 0x22;
    set16(ddr5, 0x15, 0xFFFF);
    set32(ddr5, 0x54, 70000);
    set16(ddr5, 0x20, 0xFFFF);
    set32(ddr5, 0x58, 66000);
    put(t, 17, ddr5, {"DIMM_A2", "BANK 1", "Unknown", "Not Specified"});

    std::vector<uint8_t> empty = moduleBody();
    set16(empty, 0x0C, 0);
    put(t, 17, empty, {"DIMM_B1"});

    Smbios s = parse(t);
    EQUAL((int)s.modules.size(), 3);
    if (s.modules.size() != 3) return;
    const MemoryModule& a = s.modules[0];
    EQUAL(a.slot, "DIMM_A1");
    EQUAL(a.maker, "Kingston");
    EQUAL(a.type, "DDR4");
    EQUAL(a.form, "DIMM");
    EQUAL((double)a.sizeMB, 16384);
    EQUAL(a.rank, 2);
    EQUAL(moduleSpeed(a), "2933 of 3200 MT/s");
    const MemoryModule& b = s.modules[1];
    EQUAL((double)b.sizeMB, 48 * 1024);
    EQUAL(b.type, "DDR5");
    EQUAL(b.ratedMTs, 70000);
    EQUAL(b.configuredMTs, 66000);
    EQUAL(b.maker, "");  // "Unknown" says nothing
    EQUAL((double)s.modules[2].sizeMB, 0);
}

static void testBoard() {
    std::vector<uint8_t> t;
    put(t, 1, {1, 2, 0, 3}, {"To Be Filled By O.E.M.", "Default string", "SERIAL-123"});
    put(t, 2, {1, 2, 3, 4}, {"ASUSTeK COMPUTER INC.", "PRIME B450M-A", "Rev X.0x", "SERIAL-456"});
    put(t, 2, {1, 2, 3, 4}, {"Riser maker", "Riser", "1", "2"});
    Smbios s = parse(t);
    EQUAL(s.systemMaker, "");
    EQUAL(s.systemModel, "");
    EQUAL(s.boardMaker, "ASUSTeK COMPUTER INC.");
    EQUAL(s.boardModel, "PRIME B450M-A");
    Machine m = Machine();
    m.smbios = s;
    EQUAL(boardTitle(m), "ASUS PRIME B450M-A");
    EQUAL(shortMaker("Micro-Star International Co., Ltd."), "MSI");
    EQUAL(shortMaker("Biostar Group"), "Biostar Group");

    m.smbios.systemMaker = "HP";  // the maker is not said twice
    m.smbios.systemModel = "HP EliteBook 840 G5";
    EQUAL(boardTitle(m), "HP EliteBook 840 G5");
}

// Whatever the firmware puts in the table, the parser has to stay inside it.
static void testDamagedTables() {
    std::vector<uint8_t> good;
    put(good, 0, {1, 2, 0, 0, 3}, {"Vendor", "1.0", "01/01/2024"});
    put(good, 17, moduleBody(), {"A", "B", "C", "D"});
    put(good, 127, {}, {});

    for (size_t n = 0; n <= good.size(); n++) {
        std::vector<uint8_t> cut(good.begin(), good.begin() + n);
        parse(cut);
    }
    uint32_t x = 1;
    for (int round = 0; round < 20000; round++) {
        std::vector<uint8_t> bad = good;
        for (int k = 0; k < 4; k++) {
            x = x * 1664525 + 1013904223;
            bad[(x >> 8) % bad.size()] = uint8_t(x >> 24);
        }
        parse(bad);
    }
    std::vector<uint8_t> zeroLength(64, 0);
    EQUAL((int)parse(zeroLength).modules.size(), 0);
    CHECK(parse(good).valid);
}

// ---- clocks ----

static void testBusEstimate() {
    BusEstimate e = estimateBus(3990.8);  // 40 x 99.77
    CHECK(e.fromMeasurement);
    EQUAL(e.multiplier, 40);
    CHECK(std::fabs(e.busMHz - 99.77) < 0.001);

    e = estimateBus(1250);  // taken while the clock was changing
    CHECK(!e.fromMeasurement);
    EQUAL(e.busMHz, 100);
    EQUAL(e.multiplier, 12.5);

    e = estimateBus(0);
    CHECK(!e.fromMeasurement);
}

static void testSensorNames() {
    CHECK(isProcessorZone("\\_TZ.CPUZ"));
    CHECK(isProcessorZone("\\_SB.PCI0.LPCB.TCPU"));
    CHECK(!isProcessorZone("\\_TZ.TZ00"));
    CHECK(!isProcessorZone("\\_SB.CPUS.BATZ"));  // the path mentions it, the zone does not
    CHECK(isPackageMeter("RAPL_Package0_PKG"));
    CHECK(!isPackageMeter("RAPL_Package0_PP0"));
    CHECK(!isPackageMeter("_Total"));
    EQUAL(degrees(0), "Not reported");
    EQUAL(watts(3.94), "3.9 W");
}

static void testDriveHealth() {
    std::vector<uint8_t> log(512, 0);
    auto put64 = [&](size_t at, uint64_t v) { memcpy(&log[at], &v, 8); };
    log[1] = 314 & 0xFF, log[2] = 314 >> 8;  // kelvin
    log[5] = 2;
    put64(32, 9928734);
    put64(48, 9976336);
    put64(112, 1034);
    put64(128, 809);
    put64(144, 24);
    DriveHealth h = DriveHealth();
    CHECK(decodeNvmeLog(log.data(), log.size(), &h));
    EQUAL(h.celsius, 41.0);
    EQUAL(h.lifeUsed, 2);
    EQUAL(h.hours, 809u);
    EQUAL(h.starts, 1034u);
    EQUAL(h.unsafeStops, 24u);
    EQUAL(driveBytes(h.bytesWritten), "5.1 TB");
    EQUAL(h.verdict, "Healthy");

    log[0] = 4;  // the drive itself reports lost reliability
    h = DriveHealth();
    h.verdict = "Healthy";
    CHECK(decodeNvmeLog(log.data(), log.size(), &h));
    EQUAL(h.verdict, "Warning");

    h = DriveHealth();
    CHECK(!decodeNvmeLog(log.data(), 100, &h));
    std::vector<uint8_t> empty(512, 0);
    CHECK(!decodeNvmeLog(empty.data(), empty.size(), &h));
    CHECK(!h.hasLog);

    EQUAL(driveBytes(512110190592ull), "512 GB");
    EQUAL(driveBytes(1000204886016ull), "1 TB");
    EQUAL(driveBytes(999999999999ull), "1 TB");
    EQUAL(driveBytes(62537072640ull), "63 GB");

    Drive d = Drive();
    d.bus = "USB";
    EQUAL(d.kind(), "USB drive");
    d.hardDisk = true;
    EQUAL(d.kind(), "USB hard disk");
    EQUAL(d.usedFraction(), 0.0);
    d.volumes = {{"D:", "NTFS", 300, 100}, {"E:", "", 100, 100}};
    EQUAL(d.usedFraction(), 0.5);
}

static void testBattery() {
    Battery b = Battery();
    EQUAL(b.health(), 0.0);
    b.designedMWh = 50000;
    b.fullMWh = 20000;
    EQUAL(b.health(), 0.4);
    b.fullMWh = 51000;  // a new one often holds a little more than it says
    EQUAL(b.health(), 1.0);
    EQUAL(chemistryName("LIon"), "Lithium ion");
    EQUAL(chemistryName("LiP"), "Lithium polymer");
    EQUAL(chemistryName("XYZ"), "XYZ");

    BatteryLive live = BatteryLive();
    EQUAL(batteryState(live), "Not reported");
    live.known = live.discharging = true;
    EQUAL(batteryState(live), "Discharging");
    live.minutesLeft = 161;
    EQUAL(batteryState(live), "Discharging, 2 h 41 min left");
    live.discharging = false;
    live.pluggedIn = true;
    live.charge = 0.8;
    EQUAL(batteryState(live), "On the charger, not charging");
}

static void testThisMachine() {
    for (const Drive& d : readDrives()) {
        uint64_t total = 0;
        for (const Volume& v : d.volumes) total += v.total;
        CHECK(total <= d.bytes);
        CHECK(!d.model.empty());
    }
    for (const Battery& b : readBatteries()) CHECK(readBatteryLive(b).known);

    Topology t = readTopology();
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    CHECK(!t.cores.empty());
    CHECK(t.logical >= (int)si.dwNumberOfProcessors);
    CHECK(t.packages >= 1);

    TscClock clock;
    Sleep(200);
    double tsc = clock.mhz();
    CHECK(tsc > 500 && tsc < 8000);
    double first = measureCore(t.cores[0], tsc);
    CHECK(first > 100 && first < 8000);

    // CPUID leaf 4 describes the same L1 data cache that Windows reports.
    CpuIdentity id = readCpuIdentity();
    if (id.vendor == "GenuineIntel" && !t.hybrid() && !t.caches.empty()) {
        Regs r = cpuid(4, 0);
        uint32_t ways = (r.ebx >> 22) + 1, parts = (r.ebx >> 12 & 0x3FF) + 1;
        uint32_t line = (r.ebx & 0xFFF) + 1, sets = r.ecx + 1;
        for (const Cache& c : t.caches)
            if (c.level == 1 && c.type == 'D') {
                EQUAL(c.sizeKB, ways * parts * line * sets / 1024);
                EQUAL(c.ways, (int)ways);
            }
    }
}

// The report is meant to be shared, so no serial number may reach it.
static void testReportHasNoSerials() {
    Machine m = readMachine();
    std::string text = makeReport(m, {}, 0, Sensed(), NULL);
    CHECK(text.find("Processor") != std::string::npos);

    UINT size = GetSystemFirmwareTable(0x52534D42, 0, NULL, 0);
    std::vector<uint8_t> raw(size);
    GetSystemFirmwareTable(0x52534D42, 0, raw.data(), size);
    struct {
        int type;
        size_t field;
    } serials[] = {{1, 0x07}, {2, 0x07}, {3, 0x07}, {17, 0x18}};
    for (size_t p = 8; p + 4 <= raw.size();) {
        size_t formatted = raw[p + 1], s = p + formatted;
        if (formatted < 4 || s >= raw.size()) break;
        std::vector<std::string> strings;
        while (s < raw.size() && raw[s]) {
            strings.push_back(std::string((const char*)&raw[s]));
            s += strings.back().size() + 1;
        }
        for (const auto& f : serials) {
            if (raw[p] != f.type || f.field >= formatted) continue;
            unsigned index = raw[p + f.field];
            if (index == 0 || index > strings.size()) continue;
            std::string serial = trim(strings[index - 1]);
            if (serial.size() >= 6) CHECK(text.find(serial) == std::string::npos);
        }
        p = s + (strings.empty() ? 2 : 1);
    }
}

// The same promise for drives. The serial number sits in the very block that
// the model name is read from.
static void testReportHasNoDriveSerials() {
    Machine m = readMachine();
    std::string text = makeReport(m, {}, 0, Sensed(), NULL);
    CHECK(m.drives.empty() || text.find(m.drives[0].model) != std::string::npos);
    for (const Drive& d : m.drives) {
        std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(d.number);
        HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        DWORD query[3] = {0, 0, 0}, got = 0;
        std::vector<char> raw(4097, 0);
        BOOL ok = DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, query, sizeof query, raw.data(), 4096, &got, NULL);
        CloseHandle(h);
        DWORD at;
        memcpy(&at, &raw[24], sizeof at);  // SerialNumberOffset
        if (!ok || !at || at >= got) continue;
        std::string serial = trim(&raw[at]);
        if (serial.size() >= 6) CHECK(text.find(serial) == std::string::npos);
    }
}

static void testBenchWork() {
    CHECK(benchUnit(1) == benchUnit(1));
    CHECK(benchUnit(1) != benchUnit(2));
}

int main() {
    testSignature();
    testCodeNames();
    testBrand();
    testFeatures();
    testMemoryModules();
    testBoard();
    testDamagedTables();
    testBusEstimate();
    testSensorNames();
    testDriveHealth();
    testBattery();
    testThisMachine();
    testReportHasNoSerials();
    testReportHasNoDriveSerials();
    testBenchWork();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}

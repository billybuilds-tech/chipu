#include "machine.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "text.h"
#include "winapi.h"

#ifndef PF_VIRT_FIRMWARE_ENABLED
#define PF_VIRT_FIRMWARE_ENABLED 21
#endif

static bool hasFeature(const CpuIdentity& c, const char* name) {
    return std::find(c.features.begin(), c.features.end(), name) != c.features.end();
}

// When Windows runs on top of Hyper-V, the CPU hides VT-x from everything else.
// Asking the hypervisor whether this is its root partition tells a host apart
// from a guest.
static bool insideVirtualMachine(const CpuIdentity& c) {
    if (!c.hypervisor) return false;
    Regs r = cpuid(0x40000000);
    char v[13] = {0};
    memcpy(v, &r.ebx, 4);
    memcpy(v + 4, &r.ecx, 4);
    memcpy(v + 8, &r.edx, 4);
    bool hyperV = strcmp(v, "Microsoft Hv") == 0;
    return !(hyperV && r.eax >= 0x40000003 && (cpuid(0x40000003).ebx & 1));
}

static std::string readVirtualization(const CpuIdentity& c, bool virtualMachine) {
    if (virtualMachine) return "Running in a virtual machine";
    if (c.hypervisor) return "On, used by Hyper-V";
    const char* name = hasFeature(c, "VT-x") ? "VT-x" : hasFeature(c, "AMD-V") ? "AMD-V" : "";
    if (!*name) return "Not supported";
    return IsProcessorFeaturePresent(PF_VIRT_FIRMWARE_ENABLED) ? format("%s, on", name)
                                                               : format("%s, off in firmware", name);
}

static std::string readFirmwareType() {
    typedef BOOL(WINAPI * Fn)(int*);
    Fn get = systemFunction<Fn>(L"kernel32.dll", "GetFirmwareType");
    int type = 0;
    if (!get || !get(&type)) return "";
    return type == 2 ? "UEFI" : type == 1 ? "Legacy BIOS" : "";
}

static std::string readSecureBoot() {
    DWORD on = 0, size = sizeof on;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State",
                     L"UEFISecureBootEnabled", RRF_RT_REG_DWORD, NULL, &on, &size) != ERROR_SUCCESS)
        return "";
    return on ? "On" : "Off";
}

Machine readMachine() {
    Machine m;
    m.cpu = readCpuIdentity();
    m.topology = readTopology();
    m.smbios = readSmbios();
    m.pci = readPciDevices();
    m.gpus = readGpus();
    m.drives = readDrives();
    m.batteries = readBatteries();
    m.virtualMachine = insideVirtualMachine(m.cpu);
    m.virtualization = readVirtualization(m.cpu, m.virtualMachine);
    m.firmware = readFirmwareType();
    m.secureBoot = readSecureBoot();
    MEMORYSTATUSEX mem;
    mem.dwLength = sizeof mem;
    m.usableRam = GlobalMemoryStatusEx(&mem) ? mem.ullTotalPhys : 0;
    return m;
}

const PciDevice* Machine::hostBridge() const {
    for (const PciDevice& d : pci)
        if (d.bus == 0 && d.slot == 0 && d.function == 0) return &d;
    return NULL;
}

const PciDevice* Machine::southbridge() const {
    for (const PciDevice& d : pci)
        if (d.classCode == 0x0601) return &d;
    return NULL;
}

const PciDevice* Machine::find(uint32_t vendor, uint32_t device) const {
    for (const PciDevice& d : pci)
        if (d.vendor == vendor && d.device == device) return &d;
    return NULL;
}

std::vector<const PciDevice*> Machine::linkedDevices() const {
    std::vector<const PciDevice*> out;
    for (const PciDevice& d : pci)
        if (d.linkGen && d.linkWidth && d.classCode != 0x0604) out.push_back(&d);
    std::sort(out.begin(), out.end(), [](const PciDevice* a, const PciDevice* b) {
        return a->linkGen * a->linkWidth > b->linkGen * b->linkWidth;
    });
    return out;
}

std::string Machine::coreName(size_t index) const {
    if (!topology.hybrid()) return format("Core %d", (int)index);
    int top = 0, same = 0;
    for (const Core& c : topology.cores) top = std::max(top, c.efficiencyClass);
    bool fast = topology.cores[index].efficiencyClass == top;
    for (size_t i = 0; i < index; i++) same += (topology.cores[i].efficiencyClass == top) == fast;
    return format("%s-core %d", fast ? "P" : "E", same);
}

// Intel puts its integrated graphics on bus 0. AMD does not, but reserves only
// a little memory for it, while its cards start at 2 GB.
bool Machine::integrated(const Gpu& gpu) const {
    const PciDevice* d = find(gpu.vendor, gpu.device);
    if (gpu.vendor == 0x8086) return d && d->bus == 0;
    return gpu.vendor == 0x1002 && gpu.dedicatedBytes < (1ull << 30);
}

bool Machine::hasIntegratedGpu() const {
    for (const Gpu& g : gpus)
        if (integrated(g)) return true;
    return false;
}

std::string withoutMarks(std::string s) {
    const char* marks[] = {"(R)", "(TM)", "(r)", "(tm)"};
    for (const char* m : marks)
        for (size_t p; (p = s.find(m)) != std::string::npos;) s.erase(p, strlen(m));
    return s;
}

static void add(std::vector<Field>& f, const char* label, const std::string& value) {
    if (!value.empty()) f.push_back(Field{label, value});
}

std::vector<Field> processorFields(const Machine& m) {
    const CpuIdentity& c = m.cpu;
    const Signature& s = c.signature;
    std::vector<Field> f;
    add(f, "Cores", describeCores(m.topology));
    add(f, "Socket", m.smbios.cpuSocket);
    add(f, "Code name", c.code.name.empty() ? "Not in the table" : c.code.name);
    add(f, "Process", c.code.process);
    add(f, "Family", format("%X (ext. %X)", s.family, s.extFamily));
    add(f, "Model", format("%X (ext. %X)", s.model, s.extModel));
    add(f, "Stepping", format("%X", s.stepping));
    add(f, "CPUID", format("%08X", s.raw));
    add(f, "Microcode", c.microcode ? format("0x%X", c.microcode) : "Not reported");
    add(f, "Virtualization", m.virtualization);
    return f;
}

std::vector<Field> boardFields(const Machine& m) {
    const Smbios& s = m.smbios;
    std::vector<Field> f;
    add(f, "Maker", s.boardMaker);
    add(f, "Board", s.boardModel);
    add(f, "Version", s.boardVersion);
    if (const PciDevice* d = m.hostBridge()) add(f, "Host bridge", withoutMarks(d->name));
    if (const PciDevice* d = m.southbridge()) add(f, "Chipset", withoutMarks(d->name));
    add(f, "BIOS", trim(s.biosVendor + " " + s.biosVersion));
    add(f, "BIOS date", s.biosDate);
    add(f, "Firmware", m.firmware);
    add(f, "Secure Boot", m.secureBoot);
    return f;
}

std::vector<Field> gpuFields(const Machine& m, const Gpu& g, const GpuLive& live) {
    std::vector<Field> f;
    std::string vendor = pciVendorName(g.vendor);
    add(f, "Vendor", vendor.empty() ? format("%04X", g.vendor) : vendor);
    add(f, "Device ID", format("%04X:%04X, rev. %02X", g.vendor, g.device, g.revision));
    add(f, "Dedicated memory", bytesText(g.dedicatedBytes));
    add(f, "Shared memory", bytesText(g.sharedBytes));
    add(f, "Driver", g.driverVersion);
    if (const PciDevice* d = m.find(g.vendor, g.device)) {
        std::string now = linkText(d->linkGen, d->linkWidth);
        std::string max = linkText(d->maxLinkGen, d->maxLinkWidth);
        if (!now.empty()) add(f, "Bus link", now == max ? now : now + " (up to " + max + ")");
    }
    const char* silent = "Not reported by the driver";
    std::string core = silent;
    if (live.coreMHz > 0) {
        core = format("%.0f MHz", live.coreMHz);
        if (live.coreMaxMHz > 0) core += format(" of %.0f MHz", live.coreMaxMHz);
    }
    add(f, "Core clock", core);
    add(f, "Memory clock", live.memoryMHz > 0 ? format("%.0f MHz", live.memoryMHz) : "");
    add(f, "Temperature", live.temperatureC > 0 ? format("%.0f \xC2\xB0" "C", live.temperatureC) : silent);
    add(f, "Fan", live.fanRpm ? format("%u rpm", live.fanRpm) : "");
    return f;
}

static const char* const kSilent = "Not reported";

std::string degrees(double celsius) {
    return celsius > 0 ? format("%.0f \xC2\xB0" "C", celsius) : kSilent;
}

std::string watts(double w) { return w > 0 ? format("%.1f W", w) : kSilent; }

static const char* const kNeedsAdmin = "Needs administrator";

std::string voltageText(const DriverReading& d) {
    if (d.needsAdmin) return kNeedsAdmin;
    if (d.coreVolts <= 0) return kSilent;
    return format("%.3f V, up to %.3f V", d.coreVolts, d.highestVolts);
}

static std::string timingText(const Timings& t) {
    if (!t.cl) return kSilent;
    std::string s = format("%d-%d-%d-%d", t.cl, t.rcd, t.rp, t.ras);
    return t.mts ? s + format(" at %d MT/s", t.mts) : s;
}

std::vector<Field> timingFields(const DriverReading& d) {
    std::vector<Field> f;
    add(f, "Timings", d.needsAdmin ? kNeedsAdmin : timingText(d.full));
    if (d.needsAdmin || !d.full.cl) return f;
    std::string latency = format("%d clocks", d.full.cl);
    if (d.full.mts) latency += format(", %.1f ns", d.full.cl * 2000.0 / d.full.mts);  // two transfers per clock
    add(f, "CAS latency", latency);
    if (d.memory.cl) add(f, "Right now", timingText(d.memory));
    return f;
}

static std::string grouped(unsigned long long n) {  // 12,345
    std::string s = format("%llu", n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ",");
    return s;
}

std::vector<Field> driveFields(const Drive& d, const DriveHealth& h) {
    std::vector<Field> f;
    add(f, "Size", driveBytes(d.bytes));
    add(f, "Type", d.kind());
    add(f, "Firmware", d.firmware);
    add(f, "Health", h.verdict.empty() ? kSilent : h.verdict);
    std::string temperature = degrees(h.celsius);
    if (h.celsius > 0 && h.warningCelsius > 0) temperature += ", warns at " + degrees(h.warningCelsius);
    add(f, "Temperature", temperature);
    if (!h.hasLog) return f;
    add(f, "Life used", format("%d%%", h.lifeUsed));
    add(f, "Written", driveBytes(h.bytesWritten));
    add(f, "Read", driveBytes(h.bytesRead));
    add(f, "Powered on", format("%s hours, %s starts", grouped(h.hours).c_str(), grouped(h.starts).c_str()));
    add(f, "Unsafe stops", grouped(h.unsafeStops));
    return f;
}

std::vector<Field> batteryFields(const Battery& b, const BatteryLive& live) {
    std::vector<Field> f;
    auto wattHours = [](double wh) { return wh > 0 ? format("%.1f Wh", wh) : std::string(kSilent); };
    add(f, "State", batteryState(live));
    std::string flow = "None";
    if (live.charging || live.discharging)
        flow = live.watts > 0 ? watts(live.watts) + (live.charging ? " in" : " out") : kSilent;
    add(f, "Power", flow);
    add(f, "Voltage", live.volts > 0 ? format("%.2f V", live.volts) : kSilent);
    add(f, "Holds now", wattHours(live.remainingWh));
    add(f, "Holds when full", wattHours(b.fullMWh / 1000.0));
    add(f, "Made to hold", wattHours(b.designedMWh / 1000.0));
    add(f, "Charge cycles", b.cycles ? grouped(b.cycles) : kSilent);
    add(f, "Chemistry", b.chemistry);
    add(f, "Maker", shortMaker(b.maker));
    return f;
}

std::string shortMaker(const std::string& maker) {
    const char* known[][2] = {{"ASUSTeK", "ASUS"},     {"Micro-Star", "MSI"}, {"Gigabyte", "Gigabyte"},
                              {"Hewlett-Packard", "HP"}, {"LENOVO", "Lenovo"}, {"Dell", "Dell"},
                              {"Intel", "Intel"}};
    for (const auto& k : known)
        if (maker.compare(0, strlen(k[0]), k[0]) == 0) return k[1];
    return maker;
}

std::string boardTitle(const Machine& m) {
    const Smbios& s = m.smbios;
    std::string maker = shortMaker(s.systemModel.empty() ? s.boardMaker : s.systemMaker);
    std::string model = s.systemModel.empty() ? s.boardModel : s.systemModel;
    if (model.compare(0, maker.size(), maker) == 0) maker = "";  // "HP" + "HP EliteBook"
    std::string t = trim(maker + " " + model);
    return t.empty() ? "Unknown board" : t;
}

static unsigned long long installedMB(const Machine& m) {
    unsigned long long mb = 0;
    for (const MemoryModule& mod : m.smbios.modules) mb += mod.sizeMB;
    return mb;
}

std::string memoryTitle(const Machine& m) {
    unsigned long long mb = installedMB(m);
    std::string type;
    for (const MemoryModule& mod : m.smbios.modules)
        if (mod.sizeMB && type.empty()) type = mod.type;
    return trim(bytesText(mb ? mb << 20 : m.usableRam) + " " + type);
}

std::string memorySummary(const Machine& m) {
    int used = 0, speed = 0;
    for (const MemoryModule& mod : m.smbios.modules) {
        used += mod.sizeMB != 0;
        speed = std::max(speed, mod.configuredMTs);
    }
    std::string s = format("%d of %d slots used", used, (int)m.smbios.modules.size());
    if (speed) s += format(", running at %d MT/s", speed);
    return s;
}

std::string moduleSpeed(const MemoryModule& mod) {
    if (!mod.ratedMTs && !mod.configuredMTs) return "";
    if (!mod.ratedMTs || mod.ratedMTs == mod.configuredMTs) return format("%d MT/s", mod.configuredMTs);
    if (!mod.configuredMTs) return format("%d MT/s", mod.ratedMTs);
    return format("%d of %d MT/s", mod.configuredMTs, mod.ratedMTs);
}

static void section(std::string& out, const std::string& title) {
    out += "\r\n" + title + "\r\n" + std::string(title.size(), '-') + "\r\n";
}

static void row(std::string& out, const std::string& label, const std::string& value) {
    out += format("%-18s", label.c_str()) + value + "\r\n";
}

std::string makeReport(const Machine& m, const std::vector<double>& coreMHz, double tscMHz,
                       const Sensed& processor, const DriverReading& driver, const BenchResult* bench) {
    std::string out = "chipu " CHIPU_VERSION " report\r\n";

    section(out, "Processor");
    row(out, "Name", m.cpu.name);
    row(out, "Full name", m.cpu.brand);
    for (const Field& f : processorFields(m)) row(out, f.label, f.value);
    row(out, "Instructions", join(m.cpu.features, ", "));

    section(out, "Caches");
    for (const Cache& c : m.topology.caches)
        row(out, cacheLabel(c), format("%s, %s, %d-byte line", cacheSize(c).c_str(),
                                       cacheWays(c).c_str(), c.line));

    section(out, "Clocks, temperature and power at the time of the report");
    for (size_t i = 0; i < coreMHz.size(); i++)
        row(out, m.coreName(i), format("%.0f MHz", coreMHz[i]));
    row(out, "TSC", format("%.1f MHz", tscMHz));
    row(out, "Temperature", degrees(processor.celsius));
    row(out, "Power", watts(processor.watts));
    const bool driverRows = driver.ready || driver.needsAdmin;
    if (driverRows) row(out, "Core voltage", voltageText(driver));

    section(out, "Board");
    row(out, "System", boardTitle(m));
    for (const Field& f : boardFields(m)) row(out, f.label, f.value);
    for (const PciDevice* d : m.linkedDevices())
        row(out, linkText(d->linkGen, d->linkWidth), withoutMarks(d->name));

    section(out, "Memory");
    row(out, "Installed", memoryTitle(m));
    row(out, "Usable", bytesText(m.usableRam));
    if (driverRows)
        for (const Field& f : timingFields(driver)) row(out, f.label, f.value);
    for (size_t i = 0; i < m.smbios.modules.size(); i++) {
        const MemoryModule& mod = m.smbios.modules[i];
        std::string label = format("Slot %d", int(i + 1));
        std::vector<std::string> p;
        if (!mod.slot.empty()) p.push_back(mod.slot);
        p.push_back(mod.sizeMB ? bytesText(mod.sizeMB << 20) : "empty");
        if (!mod.sizeMB) {
            row(out, label, join(p, ", "));
            continue;
        }
        for (const std::string& s : {mod.type, mod.form, moduleSpeed(mod), mod.maker, mod.part})
            if (!s.empty()) p.push_back(s);
        row(out, label, join(p, ", "));
    }

    for (const Drive& d : m.drives) {
        section(out, "Drive");
        row(out, "Name", d.model);
        for (const Field& f : driveFields(d, readDriveHealth(d))) row(out, f.label, f.value);
        for (const Volume& v : d.volumes)
            row(out, "Volume " + v.name, format("%s free of %s, ", bytesText(v.free).c_str(),
                                                bytesText(v.total).c_str()) + v.fileSystem);
    }

    for (const Gpu& g : m.gpus) {
        section(out, "Graphics");
        row(out, "Name", withoutMarks(g.name));
        for (const Field& f : gpuFields(m, g, readGpuLive(g))) row(out, f.label, f.value);
    }

    for (const Battery& b : m.batteries) {
        section(out, "Battery");
        if (b.health() > 0) row(out, "Health", format("%.0f%% of the original capacity", b.health() * 100));
        for (const Field& f : batteryFields(b, readBatteryLive(b))) row(out, f.label, f.value);
    }

    if (bench) {
        section(out, "Benchmark");
        row(out, "One thread", format("%.0f", bench->single));
        row(out, format("%d threads", bench->threads), format("%.0f", bench->multi));
    }
    return out;
}

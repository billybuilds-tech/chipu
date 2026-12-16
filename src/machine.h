// Everything that is read once at startup, and the text report made from it.
#pragma once
#include <string>
#include <vector>

#include "battery.h"
#include "bench.h"
#include "clock.h"
#include "devices.h"
#include "identity.h"
#include "pawnio.h"
#include "sensors.h"
#include "smbios.h"
#include "storage.h"
#include "topology.h"

#define CHIPU_VERSION "0.3.0"

struct Machine {
    CpuIdentity cpu;
    Topology topology;
    Smbios smbios;
    std::vector<PciDevice> pci;
    std::vector<Gpu> gpus;
    std::vector<Drive> drives;
    std::vector<Battery> batteries;
    std::string virtualization, firmware, secureBoot;
    unsigned long long usableRam;
    bool virtualMachine;

    const PciDevice* hostBridge() const;
    const PciDevice* southbridge() const;
    const PciDevice* find(uint32_t vendor, uint32_t device) const;
    std::vector<const PciDevice*> linkedDevices() const;  // devices on a PCIe link
    std::string coreName(size_t index) const;             // "Core 3", "P-core 1"
    bool integrated(const Gpu& gpu) const;                // part of the processor
    bool hasIntegratedGpu() const;
};

struct Field {
    std::string label, value;
};

Machine readMachine();

// The same rows feed the window and the report.
std::vector<Field> processorFields(const Machine& m);
std::vector<Field> boardFields(const Machine& m);
std::vector<Field> gpuFields(const Machine& m, const Gpu& g, const GpuLive& live);
std::vector<Field> driveFields(const Drive& d, const DriveHealth& h);
std::vector<Field> batteryFields(const Battery& b, const BatteryLive& live);
std::vector<Field> timingFields(const DriverReading& d);
std::string voltageText(const DriverReading& d);  // "0.608 V, up to 1.024 V"
std::string degrees(double celsius);  // "56 °C", or "Not reported" for 0
std::string watts(double w);          // "3.9 W", or "Not reported" for 0
std::string shortMaker(const std::string& maker);  // "ASUSTeK COMPUTER INC." -> "ASUS"
std::string boardTitle(const Machine& m);
std::string memoryTitle(const Machine& m);
std::string memorySummary(const Machine& m);
std::string moduleSpeed(const MemoryModule& mod);
std::string withoutMarks(std::string s);  // drops (R) and (TM)

std::string makeReport(const Machine& m, const std::vector<double>& coreMHz, double tscMHz,
                       const Sensed& processor, const DriverReading& driver, const BenchResult* bench);

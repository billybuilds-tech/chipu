// Everything that is read once at startup, and the text report made from it.
#pragma once
#include <string>
#include <vector>

#include "bench.h"
#include "clock.h"
#include "devices.h"
#include "identity.h"
#include "smbios.h"
#include "topology.h"

#define CHIPU_VERSION "0.1.1"

struct Machine {
    CpuIdentity cpu;
    Topology topology;
    Smbios smbios;
    std::vector<PciDevice> pci;
    std::vector<Gpu> gpus;
    std::string virtualization, firmware, secureBoot;
    unsigned long long usableRam;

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
std::string shortMaker(const std::string& maker);  // "ASUSTeK COMPUTER INC." -> "ASUS"
std::string boardTitle(const Machine& m);
std::string memoryTitle(const Machine& m);
std::string memorySummary(const Machine& m);
std::string moduleSpeed(const MemoryModule& mod);
std::string withoutMarks(std::string s);  // drops (R) and (TM)

std::string makeReport(const Machine& m, const std::vector<double>& coreMHz, double tscMHz,
                       const BenchResult* bench);

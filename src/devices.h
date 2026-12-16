// PCI devices as Windows enumerated them, and graphics adapters from DXGI.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct PciDevice {
    std::string name;
    uint32_t vendor, device;
    int bus, slot, function;
    int classCode;                // base class << 8 | subclass
    int linkGen, linkWidth;       // 0 when the device is not on a PCIe link
    int maxLinkGen, maxLinkWidth;
};

std::vector<PciDevice> readPciDevices();
std::string linkText(int gen, int width);                // "PCIe 3.0 x4"
std::string pciVendorName(uint32_t vendor);              // "" when unknown

struct Gpu {
    std::string name, driverVersion;
    uint32_t vendor, device, subsystem, revision;
    uint64_t dedicatedBytes, sharedBytes;
    uint32_t luidLow;
    int32_t luidHigh;
};

struct GpuLive {  // a field is 0 when the driver does not report it
    double coreMHz, coreMaxMHz, memoryMHz, temperatureC;
    uint32_t fanRpm;
};

std::vector<Gpu> readGpus();
GpuLive readGpuLive(const Gpu& gpu);

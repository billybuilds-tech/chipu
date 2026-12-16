// Board, BIOS and memory details from the SMBIOS tables the firmware leaves in
// memory. parseSmbios works on a byte buffer and trusts none of the lengths in
// it. Serial numbers, asset tags and the system UUID are skipped on purpose so
// that a report can be shared.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct MemoryModule {
    std::string slot, bank, maker, part, type, form;
    uint64_t sizeMB;       // 0 for an empty slot
    int ratedMTs;          // what the module supports
    int configuredMTs;     // what it runs at now
    int rank;
    int millivolts;        // 0 when the firmware does not say
};

struct Smbios {
    bool valid;
    int major, minor;
    std::string biosVendor, biosVersion, biosDate;
    std::string systemMaker, systemModel;
    std::string boardMaker, boardModel, boardVersion;
    std::string cpuSocket;
    int cpuMaxMHz;
    std::vector<MemoryModule> modules;  // one per slot, empty slots included
};

Smbios parseSmbios(const uint8_t* tables, size_t length, int major, int minor);
Smbios readSmbios();

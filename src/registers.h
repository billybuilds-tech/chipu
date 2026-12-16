// Core voltage, temperature and memory timings, decoded from the processor's own registers.
// Nothing here touches hardware: the caller does the reading, so the tests can
// stand in for other processors.
#pragma once
#include <cstdint>
#include <functional>

#include "identity.h"

struct Timings {        // all 0 when not reported
    int cl, rcd, rp, ras;  // in memory clocks
    int mts;               // data rate when they were read, or 0 when not known
};

// Memory controllers that keep their timings in the same registers.
enum class Controller {
    kUnknown,
    kSandyBridge,  // and Ivy Bridge
    kHaswell,
    kSkylake,      // to Comet Lake
    kRocketLake,
    kAlderLake,    // and Raptor Lake
    kMeteorLake,   // to Panther Lake
    kZenDdr4,
    kZenDdr5
};

Controller memoryController(const Signature& s, const std::string& vendor);

// Reads 32 bits at an offset into the controller. False when that fails.
typedef std::function<bool(uint32_t offset, uint32_t* value)> ReadRegister;

Timings readTimings(Controller c, const ReadRegister& read);

// The register with the voltage of the core that reads it, or 0 for a processor
// that has none, and the volts in its value. 0 V when it holds no real voltage.
uint32_t voltageRegister(const Signature& s, const std::string& vendor);
double coreVolts(uint32_t voltageRegister, uint64_t value);

// Intel counts the temperature of the package down from the one where it starts
// to slow itself. Both come from a register; 0 when they make no sense.
const uint32_t kIntelPackageHeat = 0x1B1, kIntelHeatLimit = 0x1A2;
double packageCelsius(uint64_t packageHeat, uint64_t heatLimit);

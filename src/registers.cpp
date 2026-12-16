#include "registers.h"

static const uint32_t kIntelPerfStatus = 0x198, kAmdPstateStatus = 0xC0010293;

static bool isIntel(const std::string& vendor) { return vendor == "GenuineIntel"; }
static bool isAmd(const std::string& vendor) { return vendor == "AuthenticAMD"; }

Controller memoryController(const Signature& s, const std::string& vendor) {
    const int family = s.extFamily, model = s.extModel;
    if (isIntel(vendor) && family == 6) {
        switch (model) {
            case 0x2A: case 0x3A:
                return Controller::kSandyBridge;
            case 0x3C: case 0x46:
                return Controller::kHaswell;
            case 0x4E: case 0x5E: case 0x8E: case 0x9E: case 0xA5:
                // Not 0xA6, the Comet Lake for LPDDR4, which moved some fields.
                return Controller::kSkylake;
            case 0xA7:
                return Controller::kRocketLake;
            case 0x97: case 0x9A: case 0xB7: case 0xBA: case 0xBF:
                return Controller::kAlderLake;
            case 0xAA: case 0xB5: case 0xBD: case 0xC5: case 0xC6: case 0xCC:
                return Controller::kMeteorLake;
        }
    }
    if (isAmd(vendor)) {
        const int block = model >> 4;
        if (family == 0x17 && block < 9) return Controller::kZenDdr4;
        if (family == 0x19 && (block == 2 || block == 5)) return Controller::kZenDdr4;
        if (family == 0x19 && (block == 4 || block == 6 || block == 7)) return Controller::kZenDdr5;
        if (family == 0x1A && (block == 4 || block == 6)) return Controller::kZenDdr5;
    }
    return Controller::kUnknown;
}

// Rejects what a controller without memory, or a wrong register, would give.
static bool plausible(const Timings& t) {
    return t.cl >= 4 && t.rcd >= 4 && t.rp >= 4 && t.ras >= 8 && t.ras > t.rcd && t.ras < 400;
}

Timings readTimings(Controller c, const ReadRegister& read) {
    bool ok = c != Controller::kUnknown;
    auto at = [&](uint32_t offset) {
        uint32_t v = 0;
        if (ok) ok = read(offset, &v) && v != 0xFFFFFFFF;
        return v;
    };
    auto bits = [](uint32_t v, int low, int count) { return int(v >> low & ((1u << count) - 1)); };

    Timings t = Timings();
    switch (c) {
        case Controller::kSandyBridge: {
            const uint32_t channel = at(0x5004) & 0xFFFF ? 0 : 0x400;  // the first one with memory
            const uint32_t v = at(0x4000 + channel);
            t = {bits(v, 8, 4), bits(v, 0, 4), bits(v, 4, 4), bits(v, 16, 8), 0};
            break;
        }
        case Controller::kHaswell: {
            const uint32_t channel = at(0x5004) & 0xFFFF ? 0 : 0x400;
            const uint32_t v = at(0x4000 + channel);
            t = {bits(at(0x4014 + channel), 0, 5), bits(v, 0, 5), bits(v, 5, 5), bits(v, 10, 6), 0};
            break;
        }
        case Controller::kSkylake:
        case Controller::kRocketLake: {
            const uint32_t channel = at(0x500C) & 0x003F003F ? 0 : 0x400;
            const uint32_t v = at(0x4000 + channel);
            const bool skylake = c == Controller::kSkylake;
            // One field holds both tRCD and tRP.
            t = {bits(at(0x4070 + channel), 16, 5), bits(v, 0, 6), bits(v, 0, 6),
                 bits(v, skylake ? 8 : 9, 7), 0};
            if (skylake) {
                const uint32_t clock = at(0x5918);
                const int ratio = bits(clock, 0, 7);
                if (ratio >= 3) t.mts = int(ratio * (clock & 0x80 ? 100 : 400 / 3.0) + 0.5);
            }
            break;
        }
        case Controller::kAlderLake: {
            const uint32_t channel = at(0xD80C) & 0x007F007F ? 0 : 0x10000;
            const uint32_t v = at(0xE004 + channel);
            t = {bits(at(0xE070 + channel), 16, 7), bits(v, 19, 8), bits(at(0xE000 + channel), 0, 8),
                 bits(v, 10, 9), 0};
            break;
        }
        case Controller::kMeteorLake: {
            uint32_t channel = 0;
            for (uint32_t candidate : {0x0, 0x800, 0x10000, 0x10800}) {
                uint32_t size = 0;
                if (!read(0xD80C + (candidate & 0x10000) + (candidate & 0x800 ? 4 : 0), &size)) continue;
                if (size == 0xFFFFFFFF || !(size & 0x007F007F)) continue;
                channel = candidate;
                break;
            }
            t = {bits(at(0xE070 + channel), 16, 7), bits(at(0xE138 + channel), 22, 8),
                 bits(at(0xE000 + channel), 0, 8), bits(at(0xE004 + channel), 13, 9), 0};
            break;
        }
        case Controller::kZenDdr4:
        case Controller::kZenDdr5: {
            const uint32_t clock = c == Controller::kZenDdr4 ? 0x7F : 0xFFFF;
            const uint32_t channel = at(0x50200) & clock ? 0 : 0x100000;
            const uint32_t v = at(0x50204 + channel);
            t = {bits(v, 0, 6), bits(v, 16, 6), bits(at(0x50208 + channel), 16, 6), bits(v, 8, 7), 0};
            break;
        }
        case Controller::kUnknown:
            break;
    }
    return ok && plausible(t) ? t : Timings();
}

uint32_t voltageRegister(const Signature& s, const std::string& vendor) {
    if (isIntel(vendor) && s.extFamily == 6 && s.extModel >= 0x2A) return kIntelPerfStatus;
    // Zen 1 to 3. Later ones use another voltage scale.
    const int block = s.extModel >> 4;
    if (isAmd(vendor) && (s.extFamily == 0x17 ? block < 9
                                              : s.extFamily == 0x19 && (block == 0 || block == 2 || block == 5)))
        return kAmdPstateStatus;
    return 0;
}

double coreVolts(uint32_t voltageRegister, uint64_t value) {
    double volts = 0;
    if (voltageRegister == kIntelPerfStatus) volts = (value >> 32 & 0xFFFF) / 8192.0;
    if (voltageRegister == kAmdPstateStatus) volts = 1.55 - 0.00625 * (value >> 14 & 0xFF);
    return volts >= 0.2 && volts <= 2 ? volts : 0;
}

double packageCelsius(uint64_t packageHeat, uint64_t heatLimit) {
    const int limit = heatLimit >> 16 & 0xFF, below = packageHeat >> 16 & 0x7F;
    return limit >= 60 && limit <= 125 && below < limit ? limit - below : 0;
}

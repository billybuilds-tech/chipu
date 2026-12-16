// CPUID gives a family, model and stepping but no code name, so every tool of
// this kind carries a table. Rows are matched from the top; the first hit wins.
#include "identity.h"

namespace {

struct Row {
    char vendor;  // 'I' Intel, 'A' AMD
    int family, model, stepLo, stepHi;
    const char* name;
    const char* process;
};

const Row kRows[] = {
    {'I', 0x6, 0x0F, 0, 15, "Conroe / Merom", "65 nm"},
    {'I', 0x6, 0x17, 0, 15, "Penryn", "45 nm"},
    {'I', 0x6, 0x1D, 0, 15, "Dunnington", "45 nm"},
    {'I', 0x6, 0x1C, 0, 15, "Bonnell", "45 nm"},
    {'I', 0x6, 0x1A, 0, 15, "Nehalem", "45 nm"},
    {'I', 0x6, 0x1E, 0, 15, "Nehalem", "45 nm"},
    {'I', 0x6, 0x2E, 0, 15, "Nehalem-EX", "45 nm"},
    {'I', 0x6, 0x25, 0, 15, "Westmere", "32 nm"},
    {'I', 0x6, 0x2C, 0, 15, "Westmere-EP", "32 nm"},
    {'I', 0x6, 0x2A, 0, 15, "Sandy Bridge", "32 nm"},
    {'I', 0x6, 0x2D, 0, 15, "Sandy Bridge-E", "32 nm"},
    {'I', 0x6, 0x3A, 0, 15, "Ivy Bridge", "22 nm"},
    {'I', 0x6, 0x3E, 0, 15, "Ivy Bridge-E", "22 nm"},
    {'I', 0x6, 0x3C, 0, 15, "Haswell", "22 nm"},
    {'I', 0x6, 0x3F, 0, 15, "Haswell-E", "22 nm"},
    {'I', 0x6, 0x45, 0, 15, "Haswell-U", "22 nm"},
    {'I', 0x6, 0x46, 0, 15, "Haswell-H", "22 nm"},
    {'I', 0x6, 0x3D, 0, 15, "Broadwell-U", "14 nm"},
    {'I', 0x6, 0x47, 0, 15, "Broadwell-H", "14 nm"},
    {'I', 0x6, 0x4F, 0, 15, "Broadwell-E", "14 nm"},
    {'I', 0x6, 0x56, 0, 15, "Broadwell-DE", "14 nm"},
    {'I', 0x6, 0x4E, 0, 15, "Skylake-U", "14 nm"},
    {'I', 0x6, 0x5E, 0, 15, "Skylake", "14 nm"},
    {'I', 0x6, 0x55, 0, 4, "Skylake-X", "14 nm"},
    {'I', 0x6, 0x55, 5, 7, "Cascade Lake", "14 nm"},
    {'I', 0x6, 0x55, 10, 11, "Cooper Lake", "14 nm"},
    {'I', 0x6, 0x8E, 9, 9, "Kaby Lake-U", "14 nm"},
    {'I', 0x6, 0x8E, 10, 10, "Kaby Lake-R", "14 nm"},
    {'I', 0x6, 0x8E, 11, 11, "Whiskey Lake", "14 nm"},
    {'I', 0x6, 0x8E, 12, 12, "Whiskey Lake / Comet Lake-U", "14 nm"},
    {'I', 0x6, 0x9E, 9, 9, "Kaby Lake", "14 nm"},
    {'I', 0x6, 0x9E, 10, 13, "Coffee Lake", "14 nm"},
    {'I', 0x6, 0xA5, 0, 15, "Comet Lake", "14 nm"},
    {'I', 0x6, 0xA6, 0, 15, "Comet Lake-U", "14 nm"},
    {'I', 0x6, 0xA7, 0, 15, "Rocket Lake", "14 nm"},
    {'I', 0x6, 0x66, 0, 15, "Cannon Lake", "10 nm"},
    {'I', 0x6, 0x7E, 0, 15, "Ice Lake-U", "10 nm"},
    {'I', 0x6, 0x6A, 0, 15, "Ice Lake-SP", "10 nm"},
    {'I', 0x6, 0x8C, 0, 15, "Tiger Lake-U", "10 nm"},
    {'I', 0x6, 0x8D, 0, 15, "Tiger Lake-H", "10 nm"},
    {'I', 0x6, 0x97, 0, 15, "Alder Lake", "Intel 7"},
    {'I', 0x6, 0x9A, 0, 15, "Alder Lake-P", "Intel 7"},
    {'I', 0x6, 0xBE, 0, 15, "Alder Lake-N", "Intel 7"},
    {'I', 0x6, 0xB7, 0, 15, "Raptor Lake", "Intel 7"},
    {'I', 0x6, 0xBA, 0, 15, "Raptor Lake-P", "Intel 7"},
    {'I', 0x6, 0xBF, 0, 15, "Raptor Lake", "Intel 7"},
    {'I', 0x6, 0x8F, 0, 15, "Sapphire Rapids", "Intel 7"},
    {'I', 0x6, 0xCF, 0, 15, "Emerald Rapids", "Intel 7"},
    {'I', 0x6, 0xAA, 0, 15, "Meteor Lake", "Intel 4"},
    {'I', 0x6, 0xAD, 0, 15, "Granite Rapids", "Intel 3"},
    {'I', 0x6, 0xAF, 0, 15, "Sierra Forest", "Intel 3"},
    {'I', 0x6, 0xBD, 0, 15, "Lunar Lake", "TSMC N3B"},
    {'I', 0x6, 0xC6, 0, 15, "Arrow Lake", "TSMC N3B"},
    {'I', 0x6, 0xC5, 0, 15, "Arrow Lake-H", "TSMC N3B"},
    {'I', 0x6, 0x37, 0, 15, "Bay Trail", "22 nm"},
    {'I', 0x6, 0x4C, 0, 15, "Cherry Trail / Braswell", "14 nm"},
    {'I', 0x6, 0x5C, 0, 15, "Apollo Lake", "14 nm"},
    {'I', 0x6, 0x7A, 0, 15, "Gemini Lake", "14 nm"},
    {'I', 0x6, 0x9C, 0, 15, "Jasper Lake", "10 nm"},

    {'A', 0x10, 0x04, 0, 15, "Deneb", "45 nm"},
    {'A', 0x10, 0x0A, 0, 15, "Thuban", "45 nm"},
    {'A', 0x15, 0x01, 0, 15, "Zambezi", "32 nm"},
    {'A', 0x15, 0x02, 0, 15, "Vishera", "32 nm"},
    {'A', 0x15, 0x10, 0, 15, "Trinity", "32 nm"},
    {'A', 0x15, 0x13, 0, 15, "Richland", "32 nm"},
    {'A', 0x15, 0x30, 0, 15, "Kaveri", "28 nm"},
    {'A', 0x15, 0x60, 0, 15, "Carrizo", "28 nm"},
    {'A', 0x15, 0x65, 0, 15, "Bristol Ridge", "28 nm"},
    {'A', 0x15, 0x70, 0, 15, "Stoney Ridge", "28 nm"},
    {'A', 0x16, 0x00, 0, 15, "Kabini", "28 nm"},
    {'A', 0x16, 0x30, 0, 15, "Beema", "28 nm"},
    {'A', 0x17, 0x01, 0, 15, "Summit Ridge / Naples", "14 nm"},
    {'A', 0x17, 0x08, 0, 15, "Pinnacle Ridge", "12 nm"},
    {'A', 0x17, 0x11, 0, 15, "Raven Ridge", "14 nm"},
    {'A', 0x17, 0x18, 0, 15, "Picasso", "12 nm"},
    {'A', 0x17, 0x20, 0, 15, "Dali", "14 nm"},
    {'A', 0x17, 0x31, 0, 15, "Rome / Castle Peak", "7 nm"},
    {'A', 0x17, 0x60, 0, 15, "Renoir", "7 nm"},
    {'A', 0x17, 0x68, 0, 15, "Lucienne", "7 nm"},
    {'A', 0x17, 0x71, 0, 15, "Matisse", "7 nm"},
    {'A', 0x17, 0x90, 0, 15, "Van Gogh", "7 nm"},
    {'A', 0x17, 0xA0, 0, 15, "Mendocino", "6 nm"},
    {'A', 0x19, 0x01, 0, 15, "Milan", "7 nm"},
    {'A', 0x19, 0x08, 0, 15, "Chagall", "7 nm"},
    {'A', 0x19, 0x21, 0, 15, "Vermeer", "7 nm"},
    {'A', 0x19, 0x44, 0, 15, "Rembrandt", "6 nm"},
    {'A', 0x19, 0x50, 0, 15, "Cezanne / Barcelo", "7 nm"},
    {'A', 0x19, 0x11, 0, 15, "Genoa", "5 nm"},
    {'A', 0x19, 0x18, 0, 15, "Storm Peak", "5 nm"},
    {'A', 0x19, 0x61, 0, 15, "Raphael", "5 nm"},
    {'A', 0x19, 0x74, 0, 15, "Phoenix", "4 nm"},
    {'A', 0x19, 0x75, 0, 15, "Phoenix / Hawk Point", "4 nm"},
    {'A', 0x1A, 0x02, 0, 15, "Turin", "4 nm"},
    {'A', 0x1A, 0x24, 0, 15, "Strix Point", "4 nm"},
    {'A', 0x1A, 0x44, 0, 15, "Granite Ridge", "4 nm"},
    {'A', 0x1A, 0x60, 0, 15, "Krackan Point", "4 nm"},
    {'A', 0x1A, 0x70, 0, 15, "Strix Halo", "4 nm"},
};

bool contains(const std::string& s, const char* what) {
    return s.find(what) != std::string::npos;
}

}  // namespace

CodeName lookupCodeName(const std::string& vendor, const Signature& s, const std::string& brand) {
    CodeName out;
    char v = vendor == "GenuineIntel" ? 'I' : vendor == "AuthenticAMD" ? 'A' : 0;

    // Coffee Lake-U has the same signature as Kaby Lake-R, 0x806EA. Only the
    // model number tells the two apart.
    if (v == 'I' && s.raw == 0x806EA) {
        const char* coffee[] = {"8109U", "8259U", "8269U", "8559U", "8257U", "8557U"};
        for (const char* n : coffee)
            if (contains(brand, n)) {
                out.name = "Coffee Lake-U";
                out.process = "14 nm";
                return out;
            }
    }

    for (const Row& r : kRows) {
        if (r.vendor == v && r.family == s.extFamily && r.model == s.extModel &&
            s.stepping >= r.stepLo && s.stepping <= r.stepHi) {
            out.name = r.name;
            out.process = r.process;
            return out;
        }
    }
    return out;
}

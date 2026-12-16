#include "identity.h"

#include <windows.h>
#include <cpuid.h>

#include <cstring>

Regs cpuid(uint32_t leaf, uint32_t subleaf) {
    Regs r;
    __cpuid_count(leaf, subleaf, r.eax, r.ebx, r.ecx, r.edx);
    return r;
}

Signature decodeSignature(uint32_t eax) {
    Signature s;
    s.raw = eax;
    s.stepping = eax & 0xF;
    s.model = (eax >> 4) & 0xF;
    s.family = (eax >> 8) & 0xF;
    s.extFamily = s.family;
    if (s.family == 0xF) s.extFamily += (eax >> 20) & 0xFF;
    s.extModel = s.model;
    if (s.family == 0x6 || s.family == 0xF) s.extModel += ((eax >> 16) & 0xF) << 4;
    return s;
}

std::vector<std::string> decodeFeatures(const FeatureRegs& r) {
    struct Flag {
        uint32_t reg;
        int bit;
        const char* name;
    };
    const Flag flags[] = {
        {r.leaf1.edx, 23, "MMX"},        {r.leaf1.edx, 25, "SSE"},
        {r.leaf1.edx, 26, "SSE2"},       {r.leaf1.ecx, 0, "SSE3"},
        {r.leaf1.ecx, 9, "SSSE3"},       {r.leaf1.ecx, 19, "SSE4.1"},
        {r.leaf1.ecx, 20, "SSE4.2"},     {r.ext1.ecx, 6, "SSE4A"},
        {r.ext1.edx, 29, "x86-64"},      {r.leaf1.ecx, 25, "AES"},
        {r.leaf1.ecx, 1, "CLMUL"},       {r.leaf7.ebx, 29, "SHA"},
        {r.leaf1.ecx, 28, "AVX"},        {r.leaf7.ebx, 5, "AVX2"},
        {r.leaf1.ecx, 12, "FMA3"},       {r.leaf7sub1.eax, 4, "AVX-VNNI"},
        {r.leaf7.ebx, 16, "AVX-512F"},   {r.leaf7.ecx, 11, "AVX-512 VNNI"},
        {r.leaf7.edx, 24, "AMX"},        {r.leaf7.ebx, 3, "BMI1"},
        {r.leaf7.ebx, 8, "BMI2"},        {r.leaf7.ebx, 11, "TSX"},
        {r.leaf1.ecx, 5, "VT-x"},        {r.ext1.ecx, 2, "AMD-V"},
    };
    std::vector<std::string> out;
    for (const Flag& f : flags)
        if (f.reg >> f.bit & 1) out.push_back(f.name);
    return out;
}

static void eraseAll(std::string& s, const std::string& what) {
    for (size_t p; (p = s.find(what)) != std::string::npos;) s.erase(p, what.size());
}

std::string cleanBrand(const std::string& brand) {
    std::string s = brand;
    size_t at = s.find('@');
    if (at != std::string::npos) s.erase(at);
    for (const char* graphics : {" with Radeon", " w/ Radeon"}) {
        size_t with = s.find(graphics);
        if (with != std::string::npos) s.erase(with);
    }
    eraseAll(s, "(R)");
    eraseAll(s, "(TM)");
    eraseAll(s, "(tm)");
    eraseAll(s, " CPU");
    eraseAll(s, " Processor");

    std::string out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') i++;
        size_t end = s.find(' ', i);
        if (end == std::string::npos) end = s.size();
        std::string word = s.substr(i, end - i);
        i = end;
        // "8-Core" repeats the core count; "11th Gen" repeats the model number.
        bool coreCount = isdigit((unsigned char)word[0]) &&
                         (word.find("-Core") != std::string::npos);
        bool ordinal = word.size() > 2 && isdigit((unsigned char)word[0]) &&
                       word.compare(word.size() - 2, 2, "th") == 0;
        if (word.empty() || coreCount || ordinal || word == "Gen") continue;
        if (!out.empty()) out += ' ';
        out += word;
    }
    return out;
}

static std::string readVendor(uint32_t* maxLeaf) {
    Regs r = cpuid(0);
    *maxLeaf = r.eax;
    char v[13] = {0};
    memcpy(v, &r.ebx, 4);
    memcpy(v + 4, &r.edx, 4);
    memcpy(v + 8, &r.ecx, 4);
    return v;
}

static std::string readBrand(uint32_t maxExt) {
    if (maxExt < 0x80000004) return "";
    char b[49] = {0};
    for (uint32_t i = 0; i < 3; i++) {
        Regs r = cpuid(0x80000002 + i);
        memcpy(b + i * 16, &r, 16);
    }
    std::string s = b;
    size_t first = s.find_first_not_of(' '), last = s.find_last_not_of(' ');
    return first == std::string::npos ? "" : s.substr(first, last - first + 1);
}

uint32_t microcodeRevision(uint32_t low, uint32_t high) {
    uint32_t revision = high ? high : low;
    return revision == 0xFFFFFFFF ? 0 : revision;  // what Hyper-V shows its guests
}

// Windows copies the revision of the loaded microcode into the registry, which
// saves reading MSR 0x8B from the kernel.
static uint32_t readMicrocode() {
    uint32_t v[2] = {0, 0};
    DWORD size = sizeof v;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"Update Revision", RRF_RT_REG_BINARY, NULL, v, &size) != ERROR_SUCCESS)
        return 0;
    return microcodeRevision(v[0], v[1]);
}

CpuIdentity readCpuIdentity() {
    CpuIdentity id;
    uint32_t maxLeaf;
    id.vendor = readVendor(&maxLeaf);
    uint32_t maxExt = cpuid(0x80000000).eax;
    id.brand = readBrand(maxExt);
    id.name = id.brand.empty() ? id.vendor : cleanBrand(id.brand);

    FeatureRegs f;
    memset(&f, 0, sizeof f);
    f.leaf1 = cpuid(1);
    if (maxLeaf >= 7) {
        f.leaf7 = cpuid(7, 0);
        if (f.leaf7.eax >= 1) f.leaf7sub1 = cpuid(7, 1);
    }
    if (maxExt >= 0x80000001) f.ext1 = cpuid(0x80000001);

    id.signature = decodeSignature(f.leaf1.eax);
    id.code = lookupCodeName(id.vendor, id.signature, id.brand);
    id.features = decodeFeatures(f);
    id.hypervisor = f.leaf1.ecx >> 31 & 1;
    id.invariantTsc = maxExt >= 0x80000007 && (cpuid(0x80000007).edx >> 8 & 1);
    id.microcode = readMicrocode();
    return id;
}

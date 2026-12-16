// CPU identity from the CPUID instruction. The decode* functions take register
// values and touch no hardware, so the tests can feed them other processors.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Regs {
    uint32_t eax, ebx, ecx, edx;
};

Regs cpuid(uint32_t leaf, uint32_t subleaf = 0);

struct Signature {
    uint32_t raw;
    int stepping, model, family;  // as encoded in the low 12 bits
    int extModel, extFamily;      // combined with the extended fields
};

Signature decodeSignature(uint32_t leaf1Eax);

struct FeatureRegs {
    Regs leaf1, leaf7, leaf7sub1, ext1;
};

std::vector<std::string> decodeFeatures(const FeatureRegs& r);

// "Intel(R) Core(TM) i7-8650U CPU @ 1.90GHz" -> "Intel Core i7-8650U"
std::string cleanBrand(const std::string& brand);

struct CodeName {
    std::string name;     // empty when the model is not in the table
    std::string process;
};

CodeName lookupCodeName(const std::string& vendor, const Signature& s, const std::string& brand);

struct CpuIdentity {
    std::string vendor, brand, name;
    Signature signature;
    CodeName code;
    std::vector<std::string> features;
    bool hypervisor;
    bool invariantTsc;
    uint32_t microcode;  // 0 when Windows does not report it
};

// From the two halves of the registry value; 0 when it holds no real revision.
uint32_t microcodeRevision(uint32_t low, uint32_t high);

CpuIdentity readCpuIdentity();

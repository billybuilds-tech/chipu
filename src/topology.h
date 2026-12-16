// Cores and caches as Windows describes them. This covers processors that mix
// two kinds of core, where one CPUID answer would not hold for every core.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Core {
    uint16_t group;
    uint64_t mask;        // logical processors of this core within the group
    int threads;
    int efficiencyClass;  // higher is faster; equal everywhere on most processors
};

struct Cache {
    int level;
    char type;  // 'D' data, 'I' instruction, 'U' unified
    uint32_t sizeKB;
    int ways;   // 0xFF means fully associative
    int line;
    int count;  // how many identical caches the machine has
};

struct Topology {
    int packages;
    int logical;
    std::vector<Core> cores;
    std::vector<Cache> caches;
    bool hybrid() const;
};

// Keeps the calling thread on the first thread of a core while it lives.
class PinnedTo {
public:
    explicit PinnedTo(const Core& core);
    ~PinnedTo();
    bool ok() const { return ok_; }

private:
    PinnedTo(const PinnedTo&);
    void operator=(const PinnedTo&);

    uint16_t group_;
    uint64_t mask_;  // where the thread could run before
    bool ok_;
};

Topology readTopology();
std::string describeCores(const Topology& t);  // "4 cores, 8 threads"
std::string cacheLabel(const Cache& c);        // "L1 data"
std::string cacheSize(const Cache& c);         // "4 x 32 KB"
std::string cacheWays(const Cache& c);         // "8-way"

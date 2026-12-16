#include "topology.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "text.h"

static int popcount(uint64_t v) {
    int n = 0;
    for (; v; v &= v - 1) n++;
    return n;
}

static std::vector<uint8_t> query(LOGICAL_PROCESSOR_RELATIONSHIP rel) {
    DWORD len = 0;
    GetLogicalProcessorInformationEx(rel, NULL, &len);
    std::vector<uint8_t> buf(len);
    if (!len || !GetLogicalProcessorInformationEx(
                    rel, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len))
        buf.clear();
    return buf;
}

// Field offsets are read from raw bytes because older MinGW headers predate
// EfficiencyClass.
template <typename F>
static void forEach(const std::vector<uint8_t>& buf, F f) {
    for (size_t pos = 0; pos + 8 <= buf.size();) {
        uint32_t size;
        memcpy(&size, &buf[pos + 4], 4);
        if (size < 8 || pos + size > buf.size()) break;
        f(&buf[pos + 8]);
        pos += size;
    }
}

bool Topology::hybrid() const {
    for (const Core& c : cores)
        if (c.efficiencyClass != cores[0].efficiencyClass) return true;
    return false;
}

Topology readTopology() {
    Topology t;
    t.packages = 0;
    t.logical = 0;
    forEach(query(RelationProcessorPackage), [&](const uint8_t*) { t.packages++; });

    forEach(query(RelationProcessorCore), [&](const uint8_t* p) {
        GROUP_AFFINITY a;
        memcpy(&a, p + 24, sizeof a);
        Core c;
        c.efficiencyClass = p[1];
        c.group = a.Group;
        c.mask = a.Mask;
        c.threads = popcount(a.Mask);
        t.logical += c.threads;
        t.cores.push_back(c);
    });

    forEach(query(RelationCache), [&](const uint8_t* p) {
        Cache c;
        uint16_t line;
        uint32_t size, type;
        memcpy(&line, p + 2, 2);
        memcpy(&size, p + 4, 4);
        memcpy(&type, p + 8, 4);
        if (type > 2) return;  // trace cache
        c.level = p[0];
        c.ways = p[1];
        c.line = line;
        c.sizeKB = size / 1024;
        c.type = type == 0 ? 'U' : type == 1 ? 'I' : 'D';
        c.count = 1;
        for (Cache& k : t.caches) {
            if (k.level == c.level && k.type == c.type && k.sizeKB == c.sizeKB &&
                k.ways == c.ways && k.line == c.line) {
                k.count++;
                return;
            }
        }
        t.caches.push_back(c);
    });
    std::sort(t.caches.begin(), t.caches.end(), [](const Cache& a, const Cache& b) {
        if (a.level != b.level) return a.level < b.level;
        if (a.type != b.type) return a.type < b.type;
        return a.sizeKB > b.sizeKB;
    });
    return t;
}

PinnedTo::PinnedTo(const Core& core) : group_(0), mask_(0) {
    GROUP_AFFINITY want, old;
    memset(&want, 0, sizeof want);
    want.Group = core.group;
    want.Mask = core.mask & (~core.mask + 1);
    ok_ = SetThreadGroupAffinity(GetCurrentThread(), &want, &old) != 0;
    if (!ok_) return;
    group_ = old.Group;
    mask_ = old.Mask;
}

PinnedTo::~PinnedTo() {
    if (!ok_) return;
    GROUP_AFFINITY old;
    memset(&old, 0, sizeof old);
    old.Group = group_;
    old.Mask = mask_;
    SetThreadGroupAffinity(GetCurrentThread(), &old, NULL);
}

std::string describeCores(const Topology& t) {
    std::string s = format("%d cores, %d threads", (int)t.cores.size(), t.logical);
    if (!t.hybrid()) return s;
    int top = 0, fast = 0;
    for (const Core& c : t.cores) top = std::max(top, c.efficiencyClass);
    for (const Core& c : t.cores) fast += c.efficiencyClass == top;
    return format("%d P + %d E cores, %d threads", fast, (int)t.cores.size() - fast, t.logical);
}

std::string cacheLabel(const Cache& c) {
    return format("L%d%s", c.level, c.type == 'D' ? " data" : c.type == 'I' ? " instruction" : "");
}

std::string cacheSize(const Cache& c) {
    std::string size = c.sizeKB >= 1024 && c.sizeKB % 1024 == 0
                           ? format("%u MB", c.sizeKB / 1024)
                           : format("%u KB", c.sizeKB);
    return c.count > 1 ? format("%d x ", c.count) + size : size;
}

std::string cacheWays(const Cache& c) {
    return c.ways == 0xFF ? "full" : format("%d-way", c.ways);
}

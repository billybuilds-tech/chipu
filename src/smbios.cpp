#include "smbios.h"

#include <windows.h>

#include <cstring>

#include "text.h"

namespace {

// One structure: a formatted area followed by its strings.
class Record {
public:
    Record(const uint8_t* p, size_t formatted, const uint8_t* strings, const uint8_t* end)
        : p_(p), formatted_(formatted), strings_(strings), end_(end) {}

    uint8_t type() const { return p_[0]; }
    bool has(size_t off, size_t n) const { return off + n <= formatted_; }
    uint32_t u8(size_t off) const { return has(off, 1) ? p_[off] : 0; }
    uint32_t u16(size_t off) const { return has(off, 2) ? p_[off] | p_[off + 1] << 8 : 0; }
    uint32_t u32(size_t off) const { return has(off, 4) ? u16(off) | u16(off + 2) << 16 : 0; }

    std::string str(size_t off) const {
        unsigned index = u8(off);
        const uint8_t* s = strings_;
        while (index && s < end_ && *s) {
            size_t n = strnlen((const char*)s, end_ - s);
            if (--index == 0) return clean(std::string((const char*)s, n));
            s += n + 1;
        }
        return "";
    }

private:
    // Boards often ship with the template text still in place.
    static std::string clean(const std::string& raw) {
        std::string s = trim(raw);
        const char* fillers[] = {"To Be Filled By O.E.M.", "To be filled by O.E.M.",
                                 "Default string",         "System manufacturer",
                                 "System Product Name",    "Not Specified",
                                 "Unknown",                "None"};
        for (const char* f : fillers)
            if (s == f) return "";
        return s;
    }

    const uint8_t* p_;
    size_t formatted_;
    const uint8_t* strings_;
    const uint8_t* end_;
};

const char* memoryType(int t) {
    switch (t) {
        case 0x12: return "DDR";
        case 0x13: return "DDR2";
        case 0x18: return "DDR3";
        case 0x1A: return "DDR4";
        case 0x1B: return "LPDDR";
        case 0x1C: return "LPDDR2";
        case 0x1D: return "LPDDR3";
        case 0x1E: return "LPDDR4";
        case 0x20: return "HBM";
        case 0x21: return "HBM2";
        case 0x22: return "DDR5";
        case 0x23: return "LPDDR5";
        default: return "";
    }
}

const char* formFactor(int f) {
    switch (f) {
        case 0x09: return "DIMM";
        case 0x0B: return "Soldered";
        case 0x0D: return "SO-DIMM";
        case 0x10: return "Die";
        default: return "";
    }
}

// "Processor upgrade" codes, limited to sockets since LGA775 and AM2.
const char* socketName(int code) {
    switch (code) {
        case 0x15: return "LGA775";
        case 0x17: return "AM2";
        case 0x19: return "LGA1366";
        case 0x1B: return "AM3";
        case 0x1D: return "LGA1156";
        case 0x21: return "rPGA988B";
        case 0x22: return "BGA1023";
        case 0x24: return "LGA1155";
        case 0x26: return "LGA2011";
        case 0x29: return "FM1";
        case 0x2A: return "FM2";
        case 0x2B: return "LGA2011-3";
        case 0x2D: return "LGA1150";
        case 0x2E: return "BGA1168";
        case 0x2F: return "BGA1234";
        case 0x30: return "BGA1364";
        case 0x31: return "AM4";
        case 0x32: return "LGA1151";
        case 0x33: return "BGA1356";
        case 0x34: return "BGA1440";
        case 0x35: return "BGA1515";
        case 0x36: return "LGA3647";
        case 0x37: return "SP3";
        case 0x39: return "LGA2066";
        case 0x3A: return "BGA1392";
        case 0x3B: return "BGA1510";
        case 0x3C: return "BGA1528";
        case 0x3E: return "LGA1200";
        case 0x3F: return "LGA4677";
        case 0x40: return "LGA1700";
        case 0x41: return "BGA1744";
        case 0x42: return "BGA1781";
        case 0x49: return "AM5";
        case 0x4A: return "SP5";
        default: return "";
    }
}

MemoryModule readModule(const Record& r) {
    MemoryModule m;
    m.slot = r.str(0x10);
    m.bank = r.str(0x11);
    m.form = formFactor(r.u8(0x0E));
    m.type = memoryType(r.u8(0x12));
    m.maker = r.str(0x17);
    m.part = r.str(0x1A);
    m.rank = r.u8(0x1B) & 0xF;

    uint32_t size = r.u16(0x0C);
    if (size == 0 || size == 0xFFFF)
        m.sizeMB = 0;
    else if (size == 0x7FFF)
        m.sizeMB = r.u32(0x1C) & 0x7FFFFFFF;
    else if (size & 0x8000)
        m.sizeMB = (size & 0x7FFF) / 1024;
    else
        m.sizeMB = size;

    // 0xFFFF sends the reader to a 32-bit field added for DDR5 speeds.
    m.ratedMTs = r.u16(0x15) == 0xFFFF ? r.u32(0x54) : r.u16(0x15);
    m.configuredMTs = r.u16(0x20) == 0xFFFF ? r.u32(0x58) : r.u16(0x20);
    m.millivolts = r.u16(0x26);
    return m;
}

}  // namespace

Smbios parseSmbios(const uint8_t* tables, size_t length, int major, int minor) {
    Smbios s;
    s.valid = false;
    s.major = major;
    s.minor = minor;
    s.cpuMaxMHz = 0;
    const uint8_t* p = tables;
    const uint8_t* end = tables + length;
    bool haveBoard = false, haveCpu = false;

    while (end - p >= 4) {
        size_t formatted = p[1];
        if (formatted < 4 || formatted > size_t(end - p)) break;
        const uint8_t* strings = p + formatted;
        const uint8_t* next = strings;
        while (end - next >= 2 && (next[0] || next[1])) next++;
        Record r(p, formatted, strings, end);

        switch (r.type()) {
            case 0:
                s.biosVendor = r.str(0x04);
                s.biosVersion = r.str(0x05);
                s.biosDate = r.str(0x08);
                s.valid = true;
                break;
            case 1:
                s.systemMaker = r.str(0x04);
                s.systemModel = r.str(0x05);
                break;
            case 2:
                if (haveBoard) break;  // risers and daughter boards follow
                haveBoard = true;
                s.boardMaker = r.str(0x04);
                s.boardModel = r.str(0x05);
                s.boardVersion = r.str(0x06);
                break;
            case 4:
                if (haveCpu) break;
                haveCpu = true;
                s.cpuSocket = socketName(r.u8(0x19));
                if (s.cpuSocket.empty()) s.cpuSocket = r.str(0x04);
                s.cpuMaxMHz = r.u16(0x14);
                break;
            case 17:
                s.modules.push_back(readModule(r));
                break;
            case 127:
                return s;
        }
        if (end - next < 2) break;
        p = next + 2;
    }
    return s;
}

Smbios readSmbios() {
    const DWORD kProvider = 0x52534D42;  // 'RSMB'
    UINT size = GetSystemFirmwareTable(kProvider, 0, NULL, 0);
    std::vector<uint8_t> buf(size);
    if (size < 8 || GetSystemFirmwareTable(kProvider, 0, buf.data(), size) != size)
        return parseSmbios(NULL, 0, 0, 0);
    uint32_t length;
    memcpy(&length, &buf[4], 4);
    if (length > size - 8) length = size - 8;
    return parseSmbios(&buf[8], length, buf[1], buf[2]);
}

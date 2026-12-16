#include "sensors.h"

// The GCC 4.9 version of pdh.h does not compile for Windows Vista and later, so
// it is read as for XP and the one newer function is declared here.
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0502
#include <pdh.h>
#include <pdhmsg.h>
extern "C" PDH_STATUS WINAPI PdhAddEnglishCounterW(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER*);

#include <algorithm>
#include <cctype>
#include <vector>

#include "text.h"

static std::string upper(std::string s) {
    for (char& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

bool isProcessorZone(const std::string& name) {
    size_t dot = name.rfind('.');
    return upper(dot == std::string::npos ? name : name.substr(dot + 1)).find("CPU") != std::string::npos;
}

bool isPackageMeter(const std::string& name) {
    std::string s = upper(name);
    return s.compare(0, 12, "RAPL_PACKAGE") == 0 && s.size() > 4 &&
           s.compare(s.size() - 4, 4, "_PKG") == 0;
}

struct Value {
    std::string name;
    double value;
};

static std::vector<Value> values(HANDLE counter) {
    std::vector<Value> out;
    DWORD size = 0, count = 0;
    if (!counter || PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, NULL) !=
                        (PDH_STATUS)PDH_MORE_DATA)
        return out;
    std::vector<BYTE> raw(size);
    PDH_FMT_COUNTERVALUE_ITEM_W* items = (PDH_FMT_COUNTERVALUE_ITEM_W*)raw.data();
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS)
        return out;
    for (DWORD i = 0; i < count; i++)
        if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA ||
            items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
            out.push_back(Value{narrow(items[i].szName), items[i].FmtValue.doubleValue});
    return out;
}

double MovingOnly::pass(double value, ULONGLONG now) {
    if (last_ > 0 && value != last_) changedAt_ = now;
    last_ = value;
    return changedAt_ && now - changedAt_ < (ULONGLONG)kStillMs ? value : 0;
}

Sensors::Sensors() : query_(NULL), zones_(NULL), meters_(NULL), readAt_(0) {
    if (PdhOpenQueryW(NULL, 0, &query_) != ERROR_SUCCESS) {
        query_ = NULL;
        return;
    }
    if (PdhAddEnglishCounterW(query_, L"\\Thermal Zone Information(*)\\High Precision Temperature", 0,
                              &zones_) != ERROR_SUCCESS)
        zones_ = NULL;
    if (PdhAddEnglishCounterW(query_, L"\\Energy Meter(*)\\Power", 0, &meters_) != ERROR_SUCCESS)
        meters_ = NULL;
}

Sensors::~Sensors() {
    if (query_) PdhCloseQuery(query_);
}

Sensed Sensors::read() {
    Sensed s = {0, 0};
    if (!query_ || (!zones_ && !meters_)) return s;
    // Power is the energy used since the read before. After a pause that would
    // be the average of the whole pause, so a short interval starts afresh.
    if (GetTickCount64() - readAt_ > 3000) {
        PdhCollectQueryData(query_);
        Sleep(200);
    }
    PDH_STATUS status = PdhCollectQueryData(query_);
    readAt_ = GetTickCount64();
    if (status != ERROR_SUCCESS) return s;

    for (const Value& v : values(zones_)) {
        double celsius = v.value / 10 - 273.15;  // the counter is in tenths of a kelvin
        if (isProcessorZone(v.name) && celsius > 1 && celsius < 125) s.celsius = std::max(s.celsius, celsius);
    }
    s.celsius = temperature_.pass(s.celsius, readAt_);
    for (const Value& v : values(meters_))
        if (isPackageMeter(v.name) && v.value > 0 && v.value < 2e6) s.watts += v.value / 1000;
    return s;
}

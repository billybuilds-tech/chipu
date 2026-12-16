// Batteries: what they were made to hold, what they still hold, and what flows
// in or out right now.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Battery {
    std::wstring path;
    std::string name, maker, chemistry;
    uint32_t designedMWh, fullMWh;  // 0 when the battery does not report it
    uint32_t cycles;

    double health() const;  // share of the designed capacity that is left, 0 to 1; 0 when unknown
};

struct BatteryLive {  // a number is 0 when the battery does not report it
    bool known, pluggedIn, charging, discharging;
    double charge;  // 0 to 1
    double remainingWh, volts, watts;
    int minutesLeft;  // while discharging
};

std::vector<Battery> readBatteries();
BatteryLive readBatteryLive(const Battery& battery);
std::string batteryState(const BatteryLive& live);  // "Discharging, 2 h 40 min left"
std::string chemistryName(const std::string& code);  // "LION" -> "Lithium ion"

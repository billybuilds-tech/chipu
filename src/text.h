#pragma once
#include <string>
#include <vector>

std::string format(const char* fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
std::string trim(const std::string& s);
std::string join(const std::vector<std::string>& parts, const char* sep);
std::string bytesText(unsigned long long bytes);  // "8 GB", "512 MB"
std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& wide);

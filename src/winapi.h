#pragma once
#include <windows.h>

// Looks up a function that older versions of Windows lack. Null when missing.
template <class Fn>
Fn systemFunction(const wchar_t* dll, const char* name) {
    return (Fn)(void*)GetProcAddress(GetModuleHandleW(dll), name);
}

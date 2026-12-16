#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cstring>

#include "machine.h"
#include "text.h"
#include "window.h"

// chipu --report > file.txt, or chipu --report file.txt
static int writeReport(const wchar_t* path) {
    Machine m = readMachine();
    TscClock clock;
    double tsc = clock.mhz();
    std::vector<double> cores;
    for (const Core& c : m.topology.cores) cores.push_back(measureCore(c, tsc));
    Sensors sensors;
    PawnIo pawnIo(m.cpu);
    Sensed processor = sensors.read();
    DriverReading driver = pawnIo.read(m.topology);
    if (driver.celsius > 0) processor.celsius = driver.celsius;
    std::string text = makeReport(m, cores, tsc, processor, driver, NULL);

    HANDLE out;
    if (path) {
        out = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    } else {
        out = GetStdHandle(STD_OUTPUT_HANDLE);
        if ((!out || out == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
            SetConsoleOutputCP(CP_UTF8);
            out = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        }
    }
    DWORD written = 0;
    bool ok = out && out != INVALID_HANDLE_VALUE &&
              WriteFile(out, text.data(), (DWORD)text.size(), &written, NULL);
    return ok && written == text.size() ? 0 : 1;
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 1 && wcscmp(argv[1], L"--report") == 0) return writeReport(argc > 2 ? argv[2] : NULL);

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);  // for opening links
    Machine machine = readMachine();
    Window window(machine);
    if (!window.create(instance)) return 1;
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

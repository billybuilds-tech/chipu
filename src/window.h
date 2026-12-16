#pragma once
#include <windows.h>

#include <memory>
#include <string>
#include <vector>

#include "machine.h"
#include "monitor.h"
#include "painter.h"

class Window {
public:
    explicit Window(const Machine& machine);
    bool create(HINSTANCE instance);

private:
    enum Page { kCpu, kClocks, kBoard, kMemory, kStorage, kGraphics, kBattery, kBench, kMore, kPageCount };
    // Values below kPageCount select that page. A value on a page is copied with
    // kValue plus its index in values_.
    enum Command { kCopy = 100, kSave, kRunBench, kGetDriver, kElevate, kGpu = 200, kDrive = 300, kBatteryAt = 400, kValue = 1000 };
    struct Hit {
        Box box;
        int command;
    };

    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    void paint();
    void run(int command);
    void showPage(int page);
    void turnPage(int by);
    bool key(WPARAM code);
    void moveMouse(float x, float y);
    void fitToScreen();
    void applyTheme();
    void takeSample();
    void animate();
    std::string report();
    void copyReport();
    void saveReport();
    void restartElevated();
    bool copyText(const std::string& text);
    void say(const std::string& message);

    void drawRail();
    void drawMessage();
    void drawCpu();
    void drawClocks();
    void drawBoard();
    void drawMemory();
    void drawStorage();
    void drawGraphics();
    void drawBattery();
    void drawBench();
    void drawMore();

    // The band at the top of a page: title and subtitle on the left. Returns the
    // area for the drawing on the right.
    Box band(const std::string& title, const std::string& subtitle);
    void bandFacts(const std::vector<std::string>& facts);
    void bandButton(const std::string& label, int command);
    // Buttons in the band, for a computer with more than one of a part.
    void selector(const char* name, size_t count, int chosen, int firstCommand);
    float sectionTitle(const std::string& s, float x, float y, float w);
    void fieldRow(const Field& f, float x, float y, float w, float labelWidth);
    float fieldGrid(const std::vector<Field>& f, float y);  // two columns, filled downwards
    void tableHead(const std::vector<std::string>& names, const std::vector<float>& ends, float y);
    void railItem(const std::string& label, wchar_t glyph, float y, int command, bool selected);
    std::vector<double> coreLevels() const;
    double clockScale() const;
    struct ChartLook {
        D2D1_COLOR_F ground, grid, text, line, tip, tipText;
    };
    // One value over the last minute, with the reading under the mouse.
    void history(const Box& area, double Reading::*value, double top, double step,
                 std::string (*label)(double), const ChartLook& look);

    const Machine& machine_;
    HWND hwnd_;
    float dpi_;
    Theme theme_;
    Painter paint_;
    std::unique_ptr<Monitor> monitor_;
    LiveData live_;
    std::vector<double> from_, shown_;  // core clocks on their way to the latest sample
    ULONGLONG movedAt_;
    std::vector<int> pages_;  // the ones this computer has something for
    int page_, gpu_, drive_, battery_;
    std::vector<Hit> hits_;
    std::vector<std::string> values_;
    int hover_, focus_;
    bool mouseInside_;
    float mouseX_, mouseY_;
    std::string message_;
};

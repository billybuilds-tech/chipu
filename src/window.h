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
    enum Page { kCpu, kClocks, kBoard, kMemory, kGraphics, kBench, kPageCount };
    // Values below kPageCount select that page.
    enum Command { kCopy = 100, kSave, kRunBench, kGpu = 200 };
    struct Hit {
        Box box;
        int command;
    };

    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT, WPARAM, LPARAM);
    void paint();
    void run(int command);
    void showPage(int page);
    bool key(WPARAM code);
    void moveMouse(float x, float y);
    void fitToScreen();
    void applyTheme();
    std::string report();
    void copyReport();
    void saveReport();
    void say(const std::string& message);

    void drawTabs();
    void drawFooter();
    void drawCpu();
    void drawClocks();
    void drawBoard();
    void drawMemory();
    void drawGraphics();
    void drawBench();

    float heading(const std::string& title, const std::string& subtitle);  // returns the next y
    float sectionTitle(const std::string& s, float x, float y, float w);
    void fieldRow(const Field& f, float x, float y, float w, float labelWidth);
    float fieldGrid(const std::vector<Field>& f, float y);  // two columns, filled downwards
    double clockScale() const;
    void clockHistory(const Box& area);
    void button(const std::string& label, const Box& b, int command, bool primary);

    const Machine& machine_;
    HWND hwnd_;
    float dpi_;
    Theme theme_;
    Painter paint_;
    std::unique_ptr<Monitor> monitor_;
    LiveData live_;
    int page_, gpu_;
    std::vector<Hit> hits_;
    int hover_, focus_;
    bool mouseInside_;
    float mouseX_, mouseY_;
    std::string message_;
};

#include "window.h"

#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "portrait.h"
#include "text.h"
#include "winapi.h"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

namespace {

const float kWidth = 940, kHeight = 640;
const float kRail = 176, kBand = 212;
const float kMargin = 28, kX = kRail + kMargin;  // kX is the left edge of the content
const float kInner = kWidth - kRail - 2 * kMargin;
const float kBandText = 292;  // width of the text in the band
const float kRow = 27;
const float kColumnGap = 32, kColumn = (kInner - kColumnGap) / 2;
const float kBodyTop = kBand + 18, kBottom = kHeight - 14;
const UINT kSampleMessage = WM_APP + 1;
const UINT_PTR kMessageTimer = 1, kMoveTimer = 2;
const ULONGLONG kMoveMs = 220;
const DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

struct PageInfo {
    const char* name;
    wchar_t glyph;
};
const PageInfo kPages[] = {{"Processor", 0xE950}, {"Clocks", 0xE9D9},   {"Board", 0xF246},
                           {"Memory", 0xE964},    {"Storage", 0xEDA2},  {"Graphics", 0xF211},
                           {"Battery", 0xE83F},   {"Benchmark", 0xEC4A}, {"More sensors", 0xEA18}};

float windowDpi(HWND w) {
    typedef UINT(WINAPI * Fn)(HWND);
    static Fn get = systemFunction<Fn>(L"user32.dll", "GetDpiForWindow");
    if (get) return (float)get(w);
    HDC dc = GetDC(w);
    int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(w, dc);
    return (float)dpi;
}

bool animationsOn() {
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on;
}

std::string mhz(double v) { return v > 0 ? format("%.0f MHz", v) : "..."; }

int linesNeeded(Painter& p, const std::string& s, Font font, float width) {
    int lines = 1;
    std::string line;
    for (size_t i = 0; i < s.size();) {
        size_t end = std::min(s.find(' ', i), s.size());
        std::string longer = line.empty() ? s.substr(i, end - i) : line + " " + s.substr(i, end - i);
        if (!line.empty() && p.width(longer, font) > width) {
            lines++;
            longer = s.substr(i, end - i);
        }
        line = longer;
        i = end + 1;
    }
    return lines;
}

double fastest(const std::vector<double>& v) {
    return v.empty() ? 0 : *std::max_element(v.begin(), v.end());
}

}  // namespace

Window::Window(const Machine& machine)
    : machine_(machine), hwnd_(NULL), dpi_(96), live_(), movedAt_(0), page_(kCpu), gpu_(0), drive_(0),
      battery_(0),
      hover_(-1), focus_(-1), mouseInside_(false), mouseX_(0), mouseY_(0) {
    for (int i = 0; i < kPageCount; i++) {
        if (i == kStorage && machine.drives.empty()) continue;
        if (i == kBattery && machine.batteries.empty()) continue;
        if (i == kMore && (machine.virtualMachine || !PawnIo::supports(machine.cpu))) continue;
        pages_.push_back(i);
    }
}

bool Window::create(HINSTANCE instance) {
    WNDCLASSEXW c;
    memset(&c, 0, sizeof c);
    c.cbSize = sizeof c;
    c.lpfnWndProc = proc;
    c.hInstance = instance;
    c.hCursor = LoadCursorW(NULL, IDC_ARROW);
    c.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    c.lpszClassName = L"chipu";
    RegisterClassExW(&c);
    hwnd_ = CreateWindowExW(0, c.lpszClassName, L"chipu", kStyle, CW_USEDEFAULT, CW_USEDEFAULT, 100,
                            100, NULL, NULL, instance, this);
    if (!hwnd_) return false;
    fitToScreen();
    applyTheme();
    monitor_.reset(new Monitor(machine_, hwnd_, kSampleMessage));
    if (monitor_->driverReady()) pages_.erase(std::remove(pages_.begin(), pages_.end(), int(kMore)), pages_.end());
    ShowWindow(hwnd_, SW_SHOWDEFAULT);
    return true;
}

// Sizes the window for its monitor. On a screen too small for the page at the
// chosen scaling, such as 1366 x 768 at 125%, the page is drawn smaller so that
// all of it stays in view.
void Window::fitToScreen() {
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
    RECT window, client;
    GetWindowRect(hwnd_, &window);
    GetClientRect(hwnd_, &client);
    const LONG frameW = window.right - window.left - client.right;
    const LONG frameH = window.bottom - window.top - client.bottom;
    const RECT& work = mi.rcWork;

    float scale = windowDpi(hwnd_) / 96;
    scale = std::min(scale, (work.right - work.left - frameW) / kWidth);
    scale = std::min(scale, (work.bottom - work.top - frameH) / kHeight);
    dpi_ = scale * 96;

    const LONG w = LONG(kWidth * scale) + frameW, h = LONG(kHeight * scale) + frameH;
    const LONG x = std::max(work.left, std::min(window.left, work.right - w));
    const LONG y = std::max(work.top, std::min(window.top, work.bottom - h));
    SetWindowPos(hwnd_, NULL, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Window::applyTheme() {
    theme_ = systemTheme();
    BOOL dark = theme_.dark;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    // Joins the title bar to the rail. Windows 10 ignores the request.
    DwmSetWindowAttribute(hwnd_, 35 /* DWMWA_CAPTION_COLOR */, &theme_.caption, sizeof theme_.caption);
    InvalidateRect(hwnd_, NULL, FALSE);
}

LRESULT CALLBACK Window::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        Window* self = (Window*)((CREATESTRUCTW*)lp)->lpCreateParams;
        self->hwnd_ = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
    }
    Window* self = (Window*)GetWindowLongPtrW(h, GWLP_USERDATA);
    return self ? self->handle(msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

LRESULT Window::handle(UINT msg, WPARAM wp, LPARAM lp) {
    const float scale = 96 / dpi_;
    switch (msg) {
        case WM_PAINT:
            paint();
            ValidateRect(hwnd_, NULL);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            paint_.resize(hwnd_);
            if (monitor_) monitor_->setPaused(wp == SIZE_MINIMIZED);
            return 0;
        case WM_DPICHANGED: {
            const RECT* r = (const RECT*)lp;
            SetWindowPos(hwnd_, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            fitToScreen();
            InvalidateRect(hwnd_, NULL, FALSE);
            return 0;
        }
        case WM_SETTINGCHANGE:
            applyTheme();
            return 0;
        case kSampleMessage:
            takeSample();
            return 0;
        case WM_TIMER:
            if (wp == kMoveTimer) {
                animate();
            } else {
                KillTimer(hwnd_, kMessageTimer);
                message_.clear();
            }
            InvalidateRect(hwnd_, NULL, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (!mouseInside_) {
                TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&t);
                mouseInside_ = true;
            }
            moveMouse(GET_X_LPARAM(lp) * scale, GET_Y_LPARAM(lp) * scale);
            return 0;
        case WM_MOUSELEAVE:
            mouseInside_ = false;
            hover_ = -1;
            InvalidateRect(hwnd_, NULL, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            float x = GET_X_LPARAM(lp) * scale, y = GET_Y_LPARAM(lp) * scale;
            focus_ = -1;
            int command = -1;
            for (const Hit& h : hits_)
                if (h.box.contains(x, y)) command = h.command;
            if (command >= 0) run(command);
            InvalidateRect(hwnd_, NULL, FALSE);
            return 0;
        }
        case WM_KEYDOWN:
            if (key(wp)) return 0;
            break;
        case WM_DESTROY:
            monitor_.reset();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

// The bars and the die move to a new sample over a fifth of a second, so the eye
// can follow which core changed. A change too small to see is not worth the
// processor time of a dozen frames.
void Window::takeSample() {
    if (!monitor_) return;
    live_ = monitor_->snapshot();
    bool moved = false;
    if (shown_.size() == live_.coreMHz.size())
        for (size_t i = 0; i < shown_.size(); i++)
            moved |= std::fabs(live_.coreMHz[i] - shown_[i]) > 0.02 * fastest(live_.highest);
    if ((page_ == kCpu || page_ == kClocks) && moved && animationsOn()) {
        from_ = shown_;
        movedAt_ = GetTickCount64();
        SetTimer(hwnd_, kMoveTimer, 30, NULL);
    } else {
        KillTimer(hwnd_, kMoveTimer);
        shown_ = live_.coreMHz;
    }
    InvalidateRect(hwnd_, NULL, FALSE);
}

void Window::animate() {
    double t = std::min(1.0, double(GetTickCount64() - movedAt_) / kMoveMs);
    double eased = 1 - std::pow(1 - t, 4);
    for (size_t i = 0; i < shown_.size() && i < from_.size() && i < live_.coreMHz.size(); i++)
        shown_[i] = from_[i] + (live_.coreMHz[i] - from_[i]) * eased;
    if (t >= 1) KillTimer(hwnd_, kMoveTimer);
}

void Window::moveMouse(float x, float y) {
    mouseX_ = x;
    mouseY_ = y;
    int now = -1;
    for (const Hit& h : hits_)
        if (h.box.contains(x, y)) now = h.command;
    if (now != hover_ || page_ == kClocks) InvalidateRect(hwnd_, NULL, FALSE);
    hover_ = now;
}

void Window::showPage(int page) {
    page_ = page;
    hover_ = -1;
    InvalidateRect(hwnd_, NULL, FALSE);
}

void Window::turnPage(int by) {
    int n = (int)pages_.size(), at = int(std::find(pages_.begin(), pages_.end(), page_) - pages_.begin());
    showPage(pages_[(at + by + n) % n]);
}

bool Window::key(WPARAM code) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (ctrl && code == 'C') return run(kCopy), true;
    if (ctrl && code == 'S') return run(kSave), true;
    if (ctrl && code == VK_TAB) return turnPage(shift ? -1 : 1), true;
    if (code >= '1' && code < '1' + pages_.size()) return showPage(pages_[code - '1']), true;
    if (code == VK_DOWN) return turnPage(1), true;
    if (code == VK_UP) return turnPage(-1), true;
    if (code == VK_TAB) {
        // Values are left to the mouse. The report covers them for the keyboard.
        std::vector<int> stops;
        for (const Hit& h : hits_)
            if (h.command < kValue) stops.push_back(h.command);
        if (stops.empty()) return true;
        int n = (int)stops.size(), at = shift ? 0 : -1;
        for (int i = 0; i < n; i++)
            if (stops[i] == focus_) at = i;
        focus_ = stops[(at + (shift ? n - 1 : 1)) % n];
        InvalidateRect(hwnd_, NULL, FALSE);
        return true;
    }
    if (code == VK_RETURN || code == VK_SPACE) {
        for (const Hit& h : hits_)
            if (h.command == focus_) return run(focus_), true;
    }
    return false;
}

void Window::run(int command) {
    if (command < kPageCount) {
        showPage(command);
    } else if (command == kCopy) {
        copyReport();
    } else if (command == kSave) {
        saveReport();
    } else if (command == kRunBench) {
        monitor_->startBench();
        live_ = monitor_->snapshot();
    } else if (command == kGetDriver) {
        ShellExecuteW(hwnd_, L"open", L"https://pawnio.eu", NULL, NULL, SW_SHOWNORMAL);
    } else if (command == kElevate) {
        restartElevated();
    } else if (command >= kValue) {
        size_t i = command - kValue;
        if (i < values_.size() && copyText(values_[i])) say("Copied: " + values_[i]);
    } else if (command >= kBatteryAt) {
        battery_ = command - kBatteryAt;
    } else if (command >= kDrive) {
        drive_ = command - kDrive;
    } else if (command >= kGpu) {
        gpu_ = command - kGpu;
    }
    InvalidateRect(hwnd_, NULL, FALSE);
}

std::string Window::report() {
    return makeReport(machine_, live_.coreMHz, live_.tscMHz, live_.processor, live_.driver,
                      live_.runs.empty() ? NULL : &live_.runs.back());
}

void Window::say(const std::string& message) {
    message_ = message;
    SetTimer(hwnd_, kMessageTimer, 2500, NULL);
    InvalidateRect(hwnd_, NULL, FALSE);
}

bool Window::copyText(const std::string& text) {
    std::wstring w = widen(text);
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem || !OpenClipboard(hwnd_)) {
        if (mem) GlobalFree(mem);
        say("Another program is using the clipboard. Try again.");
        return false;
    }
    memcpy(GlobalLock(mem), w.c_str(), bytes);
    GlobalUnlock(mem);
    EmptyClipboard();
    bool ok = SetClipboardData(CF_UNICODETEXT, mem) != NULL;
    CloseClipboard();
    if (!ok) {
        GlobalFree(mem);
        say("Windows refused the copy. Try again.");
    }
    return ok;
}

void Window::copyReport() {
    if (copyText(report())) say("Report copied");
}

void Window::saveReport() {
    wchar_t path[MAX_PATH] = L"chipu-report.txt";
    OPENFILENAMEW o;
    memset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = hwnd_;
    o.lpstrFilter = L"Text file\0*.txt\0";
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.lpstrDefExt = L"txt";
    o.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&o)) return;
    std::string text = report();
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD written = 0;
    bool ok = f != INVALID_HANDLE_VALUE &&
              WriteFile(f, text.data(), (DWORD)text.size(), &written, NULL) && written == text.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    say(ok ? "Report saved" : "The file could not be written. Choose another folder.");
}

void Window::restartElevated() {
    wchar_t path[MAX_PATH];
    SHELLEXECUTEINFOW s;
    memset(&s, 0, sizeof s);
    s.cbSize = sizeof s;
    s.hwnd = hwnd_;
    s.lpVerb = L"runas";
    s.lpFile = path;
    s.nShow = SW_SHOWNORMAL;
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (length && length < MAX_PATH && ShellExecuteExW(&s))
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    else
        say("chipu was not restarted");
}

void Window::paint() {
    if (!paint_.begin(hwnd_, dpi_, theme_)) return;
    hits_.clear();
    values_.clear();
    drawRail();
    switch (page_) {
        case kCpu: drawCpu(); break;
        case kClocks: drawClocks(); break;
        case kBoard: drawBoard(); break;
        case kMemory: drawMemory(); break;
        case kStorage: drawStorage(); break;
        case kGraphics: drawGraphics(); break;
        case kBattery: drawBattery(); break;
        case kBench: drawBench(); break;
        case kMore: drawMore(); break;
    }
    drawMessage();
    for (const Hit& h : hits_) {
        if (h.command != focus_) continue;
        bool onBand = h.box.x > kRail && h.box.y < kBand;
        paint_.outline(h.box, onBand ? boardColors().silk : theme_.ink, 5, 2);
    }
    paint_.end();
}

void Window::railItem(const std::string& label, wchar_t glyph, float y, int command, bool selected) {
    Box b = {8, y, kRail - 16, 36};
    if (selected || hover_ == command) paint_.fill(b, theme_.selected, 5);
    paint_.icon(glyph, {b.x + 8, b.y, 24, b.h}, selected ? theme_.accent : theme_.muted);
    paint_.text(label, {b.x + 42, b.y, b.w - 46, b.h}, selected ? kStrong : kBody,
                selected || hover_ == command ? theme_.ink : theme_.muted);
    hits_.push_back(Hit{b, command});
}

void Window::drawRail() {
    paint_.fill({0, 0, kRail, kHeight}, theme_.rail);
    for (size_t i = 0; i < pages_.size(); i++) {
        const PageInfo& p = kPages[pages_[i]];
        railItem(p.name, p.glyph, 8 + i * 40.f, pages_[i], pages_[i] == page_);
    }
    float y = kHeight - 122;
    paint_.hairline(16, y + 0.5f, kRail - 16, y + 0.5f, theme_.line);
    railItem("Copy report", 0xE8C8, y + 8, kCopy, false);
    railItem("Save report", 0xE74E, y + 46, kSave, false);
    paint_.text("Version " CHIPU_VERSION, {18, kHeight - 32, kRail - 30, 20}, kSmall, theme_.muted);
}

void Window::drawMessage() {
    if (message_.empty()) return;
    float w = std::min(paint_.width(message_, kBody) + 33, kInner);
    Box b = {kX + (kInner - w) / 2, kHeight - 52, w, 34};
    paint_.fill(b, theme_.ink, 5);
    paint_.text(message_, {b.x + 16, b.y, b.w - 32, b.h}, kBody, theme_.surface);
}

Box Window::band(const std::string& title, const std::string& subtitle) {
    Box b = {kRail, 0, kWidth - kRail, kBand};
    paint_.clip(b);
    drawBoardSurface(paint_, b);
    paint_.unclip();
    const BoardColors& c = boardColors();
    float y = 24;
    // The model number comes last in a name, so a long name gets smaller type
    // and another line rather than losing its end.
    if (linesNeeded(paint_, title, kTitle, kBandText) > 2)
        y += paint_.paragraph(title, kX, y, kBandText, kLongTitle, c.silk, 26, 3);
    else
        y += paint_.paragraph(title, kX, y, kBandText, kTitle, c.silk, 33, 2);
    paint_.paragraph(subtitle, kX, y + 6, kBandText, kBody, c.silkMuted, 19, 2);
    return {kX + kBandText + 24, 0, kWidth - kX - kBandText - 24 - kMargin, kBand};
}

// Short facts in the corner of the band, set like the marking on a chip.
void Window::bandFacts(const std::vector<std::string>& facts) {
    const BoardColors& c = boardColors();
    float x = kX;
    for (const std::string& f : facts) {
        if (f.empty()) continue;
        float w = std::ceil(paint_.width(f, kSilk));
        if (x + w > kX + kBandText) break;
        if (x > kX) paint_.fill({x - 13, kBand - 33, 4, 4}, c.gold);
        paint_.text(f, {x, kBand - 41, w + 2, 20}, kSilk, c.silk);
        x += w + 22;
    }
}

void Window::bandButton(const std::string& label, int command) {
    const BoardColors& c = boardColors();
    Box b = {kX, kBand - 58, std::max(136.f, paint_.width(label, kStrong) + 36), 34};
    paint_.fill(b, c.gold, 4);
    if (hover_ == command) paint_.outline(b, c.silk, 4, 1);
    paint_.text(label, b, kStrong, c.onLit, kCenter);
    hits_.push_back(Hit{b, command});
}

float Window::sectionTitle(const std::string& s, float x, float y, float w) {
    paint_.text(s, {x, y, w, 24}, kStrong, theme_.ink);
    paint_.hairline(x, y + 27.5f, x + w, y + 27.5f, theme_.ink);
    return y + 28;
}

void Window::fieldRow(const Field& f, float x, float y, float w, float labelWidth) {
    Box b = {x - 8, y + 1, w + 16, kRow - 1};
    int command = kValue + (int)values_.size();
    if (hover_ == command) {
        paint_.fill(b, theme_.hover, 4);
        paint_.icon(0xE8C8, {x + w - 20, y, 20, kRow}, theme_.muted);
    }
    paint_.text(f.label, {x, y, labelWidth - 8, kRow}, kBody, theme_.muted);
    paint_.text(f.value, {x + labelWidth, y, w - labelWidth - (hover_ == command ? 24 : 0), kRow}, kBody,
                theme_.ink);
    paint_.hairline(x, y + kRow + 0.5f, x + w, y + kRow + 0.5f, theme_.line);
    values_.push_back(f.value);
    hits_.push_back(Hit{b, command});
}

float Window::fieldGrid(const std::vector<Field>& f, float y) {
    size_t rows = (f.size() + 1) / 2;
    for (size_t i = 0; i < f.size(); i++) {
        float x = kX + (i / rows) * (kColumn + kColumnGap);
        fieldRow(f[i], x, y + (i % rows) * kRow, kColumn, 112);
    }
    return y + rows * kRow;
}

// The first name starts at the left margin; the others end at the given offsets.
void Window::tableHead(const std::vector<std::string>& names, const std::vector<float>& ends, float y) {
    for (size_t i = 0; i < names.size(); i++)
        paint_.text(names[i], {kX, y, ends[i], 24}, kStrong, theme_.ink, i ? kRight : kLeft);
    paint_.hairline(kX, y + 27.5f, kX + kInner, y + 27.5f, theme_.ink);
}

// Clocks as brightness. An idle core keeps a little light so that the drawing
// still shows where it is.
std::vector<double> Window::coreLevels() const {
    std::vector<double> levels;
    const double top = clockScale();
    for (double v : shown_) levels.push_back(0.06 + 0.94 * std::min(1.0, v / top));
    return levels;
}

void Window::drawCpu() {
    const CpuIdentity& c = machine_.cpu;
    Box area = band(c.name, c.brand);
    bandFacts({c.code.name, c.code.process, machine_.smbios.cpuSocket});
    DieView view = {coreLevels(), shown_, machine_.hasIntegratedGpu(), false};
    drawProcessor(paint_, area, machine_, view);

    float y = fieldGrid(processorFields(machine_), kBodyTop - 6);
    paint_.text("Instructions", {kX, y + 7, 104, 20}, kBody, theme_.muted);
    std::string features = join(c.features, ", ");
    for (size_t p = 0; (p = features.find('-', p)) != std::string::npos;)
        features.replace(p, 1, "\xE2\x80\x91");  // a hyphen that does not end a line
    y += 7 + paint_.paragraph(features, kX + 112, y + 7, kInner - 112, kBody, theme_.ink, 20, 3);
    y += 12;

    const float right = kX + kColumn + kColumnGap;
    const double core = fastest(live_.coreMHz);
    BusEstimate bus = estimateBus(core);
    const bool sampled = live_.tscMHz > 0;
    float left = sectionTitle("Right now", kX, y, kColumn);
    std::vector<Field> clocks = {
        {"Fastest core", mhz(core)},
        {"Multiplier",
         core > 0 ? format("x %.*f", bus.fromMeasurement ? 0 : 1, bus.multiplier) : "..."},
        {"Bus speed", core <= 0             ? "..."
                      : bus.fromMeasurement ? format("%.2f MHz", bus.busMHz)
                                            : "100 MHz (nominal)"},
        {"Temperature", sampled ? degrees(live_.processor.celsius) : "..."},
        {"Power", sampled ? watts(live_.processor.watts) : "..."},
        {"TSC", sampled ? format("%.2f MHz", live_.tscMHz) : "..."},
    };
    // Where this pushes the TSC off the page, the report still has it.
    if (live_.driver.ready || live_.driver.needsAdmin)
        clocks.insert(clocks.end() - 1, Field{"Core voltage", voltageText(live_.driver)});
    for (const Field& f : clocks) {
        if (left + kRow > kHeight) break;
        fieldRow(f, kX, left, kColumn, 112);
        left += kRow;
    }
    float cy = sectionTitle("Caches", right, y, kColumn);
    for (const Cache& k : machine_.topology.caches) {
        if (cy + kRow > kHeight) break;
        fieldRow(Field{cacheLabel(k), cacheSize(k) + ", " + cacheWays(k)}, right, cy, kColumn, 112);
        cy += kRow;
    }
}

// Top of the clock axes: the highest clock the firmware claims, or more when a
// core has been faster than that.
double Window::clockScale() const {
    double top = fastest(live_.highest);
    int claimed = machine_.smbios.cpuMaxMHz;
    if (claimed >= 1000 && claimed <= 7000) top = std::max(top, (double)claimed);
    return std::ceil(std::max(top, 1000.0) / 500) * 500;
}

void Window::drawClocks() {
    const double core = fastest(live_.coreMHz);
    BusEstimate bus = estimateBus(core);
    Box area = band(mhz(core), "Fastest core right now");
    const Sensed& sensed = live_.processor;
    const bool multiplier = core > 0 && bus.fromMeasurement;
    bandFacts({multiplier ? format("x%.0f", bus.multiplier) : "",
               multiplier ? format("%.2f MHz bus", bus.busMHz) : "",
               sensed.celsius > 0 ? degrees(sensed.celsius) : "", sensed.watts > 0 ? watts(sensed.watts) : ""});
    const BoardColors& c = boardColors();
    const double step = clockScale() > 3000 ? 1000 : 500;
    history({area.x, 18, area.w, kBand - 36}, &Reading::mhz, std::ceil(clockScale() / step) * step, step, mhz,
            ChartLook{c.die, c.off, c.silkMuted, c.lit, c.silk, c.onLit});

    const int total = (int)machine_.topology.cores.size();
    const double top = clockScale();
    float y = kBodyTop - 8;
    if (total <= 12) {
        const std::vector<float> ends = {60, kInner - 208, kInner - 104, kInner};
        tableHead({"Core", "Now", "Lowest", "Highest"}, ends, y);
        y += 28;
        for (int i = 0; i < total; i++, y += kRow) {
            paint_.text(machine_.coreName(i), {kX, y, 72, kRow}, kBody, theme_.muted);
            Box track = {kX + 76, y + 10, kInner - 76 - 208 - 92, 8};
            double v = i < (int)shown_.size() ? shown_[i] : 0;
            paint_.fill(track, theme_.track);
            paint_.bar(track, v / top, theme_.accent);
            const std::vector<double>* columns[] = {&live_.coreMHz, &live_.lowest, &live_.highest};
            for (int k = 0; k < 3; k++)
                if (i < (int)columns[k]->size())
                    paint_.text(mhz((*columns[k])[i]), {kX, y, ends[k + 1], kRow}, kBody,
                                k ? theme_.muted : theme_.ink, kRight);
            paint_.hairline(kX, y + kRow + 0.5f, kX + kInner, y + kRow + 0.5f, theme_.line);
        }
        double hottest = 0, most = 0;
        for (const Reading& r : live_.history) {
            hottest = std::max(hottest, r.celsius);
            most = std::max(most, r.watts);
        }
        const bool charts = hottest > 0 || most > 0;
        if (total <= (charts ? 4 : 8)) {
            int claimed = machine_.smbios.cpuMaxMHz;
            std::vector<Field> f;
            f.push_back(Field{"TSC", live_.tscMHz > 0 ? format("%.2f MHz", live_.tscMHz) : "..."});
            if (claimed >= 1000 && claimed <= 7000)
                f.push_back(Field{"Maximum", format("%d MHz, from the BIOS", claimed)});
            y = fieldGrid(f, y + 20);
        }
        y += 18;
        // Temperature and power get the space that is left, if the computer
        // reports them and has few enough cores.
        const float height = std::min(kBottom - y - 34, 172.f);
        if (!charts || height < 90) return;
        const ChartLook look = {theme_.surface, theme_.line, theme_.muted, theme_.accent, theme_.ink,
                                theme_.surface};
        float x = kX;
        if (hottest > 0) {
            sectionTitle("Temperature", x, y, kColumn);
            paint_.text(degrees(sensed.celsius), {x, y, kColumn, 24}, kStrong, theme_.ink, kRight);
            history({x - 16, y + 34, kColumn + 32, height}, &Reading::celsius, hottest > 100 ? 125 : 100, 25,
                    degrees, look);
            x += kColumn + kColumnGap;
        }
        if (most > 0) {
            double grid = 1;
            for (double g : {2., 5., 10., 25., 50., 100., 250.})
                if (most > 4 * grid) grid = g;
            sectionTitle("Power", x, y, kColumn);
            paint_.text(watts(sensed.watts), {x, y, kColumn, 24}, kStrong, theme_.ink, kRight);
            history({x - 16, y + 34, kColumn + 32, height}, &Reading::watts, 4 * grid, grid, watts, look);
        }
        return;
    }
    const int shown = std::min(total, 64), columns = total <= 26 ? 2 : total <= 39 ? 3 : 4;
    const int perColumn = (shown + columns - 1) / columns;
    const float gap = 24, w = (kInner - gap * (columns - 1)) / columns;
    const float rowH = std::min(kRow, (kBottom - 20 - y) / perColumn);
    const float labelWidth = machine_.topology.hybrid() ? 64 : 56, valueWidth = columns > 3 ? 36 : 66;
    for (int i = 0; i < shown; i++) {
        float x = kX + (i / perColumn) * (w + gap), rowY = y + (i % perColumn) * rowH;
        double v = i < (int)shown_.size() ? shown_[i] : 0;
        double now = i < (int)live_.coreMHz.size() ? live_.coreMHz[i] : 0;
        paint_.text(machine_.coreName(i), {x, rowY, labelWidth, rowH}, kBody, theme_.muted);
        Box track = {x + labelWidth, rowY + rowH / 2 - 4, w - labelWidth - valueWidth, 8};
        paint_.fill(track, theme_.track);
        paint_.bar(track, v / top, theme_.accent);
        paint_.text(columns > 3 ? format("%.0f", now) : mhz(now), {x, rowY, w, rowH}, kBody, theme_.ink,
                    kRight);
    }
    if (total > shown)
        paint_.text(format("%d more cores are in the report", total - shown),
                    {kX, kBottom - 18, kInner, 20}, kSmall, theme_.muted);
}

void Window::history(const Box& area, double Reading::*value, double top, double step,
                     std::string (*label)(double), const ChartLook& look) {
    const std::vector<Reading>& h = live_.history;
    Box plot = {area.x + 50, area.y + 14, area.w - 66, area.h - 40};
    paint_.fill(area, look.ground, 5);
    for (double v = 0; v <= top + step / 100; v += step) {
        float y = std::floor(float(plot.bottom() - plot.h * v / top)) + 0.5f;
        paint_.hairline(plot.x, y, plot.right(), y, look.grid);
        std::string mark = format("%d", int(v));
        if (v >= 1000) mark.insert(1, ",");
        paint_.text(mark, {area.x + 4, y - 9, 38, 18}, kSilk, look.text, kRight);
    }
    Box axis = {plot.x, plot.bottom() + 3, plot.w, 18};
    paint_.text("60 s ago", axis, kSilk, look.text);
    paint_.text("now", axis, kSilk, look.text, kRight);
    if (h.empty()) return;

    // Nothing is sampled while the benchmark runs or the window is minimized, so
    // the line breaks there instead of bridging the gap.
    const ULONGLONG now = h.back().at;
    std::vector<D2D1_POINT_2F> p, stretch;
    std::vector<const Reading*> shown;
    for (const Reading& r : h) {
        if (r.*value <= 0) continue;
        if (!shown.empty() && r.at - shown.back()->at > 3000) {
            paint_.trace(stretch, look.line, 2);
            stretch.clear();
        }
        D2D1_POINT_2F q;
        q.x = plot.right() - float(now - r.at) / Monitor::kHistoryMs * plot.w;
        q.y = float(plot.bottom() - plot.h * std::min(1.0, r.*value / top));
        p.push_back(q);
        stretch.push_back(q);
        shown.push_back(&r);
    }
    if (p.empty()) return;
    paint_.trace(stretch, look.line, 2);

    bool reading = mouseInside_ && plot.contains(mouseX_, mouseY_) && mouseX_ >= p[0].x - 6;
    if (!reading) {
        paint_.dot(p.back().x, p.back().y, 4, look.line, look.ground);
        return;
    }
    size_t at = 0;
    for (size_t i = 1; i < p.size(); i++)
        if (std::fabs(p[i].x - mouseX_) < std::fabs(p[at].x - mouseX_)) at = i;
    paint_.hairline(p[at].x, plot.y, p[at].x, plot.bottom(), look.text);
    paint_.dot(p[at].x, p[at].y, 4, look.line, look.ground);
    int ago = int((now - shown[at]->at + 500) / 1000);
    std::string text = label(shown[at]->*value) + (ago ? format(", %d s ago", ago) : ", now");
    float w = paint_.width(text, kSmall) + 17;
    float x = p[at].x + 10 + w > plot.right() ? p[at].x - 10 - w : p[at].x + 10;
    Box tip = {x, plot.y + 4, w, 24};
    paint_.fill(tip, look.tip, 4);
    paint_.text(text, tip, kSmall, look.tipText, kCenter);
}

void Window::drawBoard() {
    const Smbios& s = machine_.smbios;
    const bool laptopOrBrand = !s.systemModel.empty();
    Box area = band(boardTitle(machine_),
                    laptopOrBrand ? "Board " + trim(shortMaker(s.boardMaker) + " " + s.boardModel)
                    : s.boardModel.empty() ? "The firmware gives no board name"
                                           : "Motherboard");
    bandFacts({machine_.firmware, s.biosDate});
    drawBoardMap(paint_, area, machine_);

    std::vector<Field> grid, wide;
    for (const Field& f : boardFields(machine_))
        (f.label == "Host bridge" || f.label == "Chipset" ? wide : grid).push_back(f);
    float y = fieldGrid(grid, kBodyTop - 6);
    for (const Field& f : wide) {
        fieldRow(f, kX, y, kInner, 112);
        y += kRow;
    }
    std::vector<const PciDevice*> linked = machine_.linkedDevices();
    if (linked.empty()) return;
    y += 18;
    tableHead({"PCI Express devices", "Runs at", "Supports"}, {300, kInner - 120, kInner}, y);
    y += 28;
    for (const PciDevice* d : linked) {
        if (y + kRow > kHeight) break;
        paint_.text(withoutMarks(d->name), {kX, y, kInner - 250, kRow}, kBody, theme_.ink);
        paint_.text(linkText(d->linkGen, d->linkWidth), {kX, y, kInner - 120, kRow}, kBody, theme_.ink,
                    kRight);
        paint_.text(linkText(d->maxLinkGen, d->maxLinkWidth), {kX, y, kInner, kRow}, kBody, theme_.muted,
                    kRight);
        paint_.hairline(kX, y + kRow + 0.5f, kX + kInner, y + kRow + 0.5f, theme_.line);
        y += kRow;
    }
}

void Window::drawMemory() {
    Box area = band(memoryTitle(machine_), memorySummary(machine_));
    drawMemoryModules(paint_, area, machine_.smbios.modules);

    float y = kBodyTop;
    paint_.text("In use", {kX, y, 96, 22}, kBody, theme_.muted);
    Box track = {kX + 112, y + 7, kInner - 112 - 124, 8};
    paint_.fill(track, theme_.track);
    if (machine_.usableRam && live_.freeRam) {
        double used = 1 - double(live_.freeRam) / machine_.usableRam;
        double gb = machine_.usableRam / 1073741824.0;
        paint_.bar(track, used, theme_.accent);
        paint_.text(format("%.1f of %.1f GB", used * gb, gb), {kX, y, kInner, 22}, kBody, theme_.ink,
                    kRight);
    }
    y += 36;
    if (live_.driver.ready || live_.driver.needsAdmin) y = fieldGrid(timingFields(live_.driver), y - 8) + 14;
    const std::vector<MemoryModule>& modules = machine_.smbios.modules;
    const float blockH = 28 + 4 * kRow + 16;
    for (size_t i = 0; i < modules.size(); i++) {
        const MemoryModule& mod = modules[i];
        float x = kX + (i % 2) * (kColumn + kColumnGap), top = y + (i / 2) * blockH;
        if (top + blockH - 16 > kHeight) {
            paint_.text(format("%d more slots are in the report", int(modules.size() - i)),
                        {kX, top - 4, kInner, 20}, kSmall, theme_.muted);
            break;
        }
        std::string slot = mod.slot.empty() ? format("Slot %d", int(i + 1)) : mod.slot;
        if (!mod.bank.empty() && mod.bank != mod.slot) slot += ", " + mod.bank;
        top = sectionTitle(slot, x, top, kColumn);
        std::vector<Field> f;
        if (!mod.sizeMB) {
            f.push_back(Field{"Module", "Empty"});
        } else {
            std::string speed = moduleSpeed(mod);
            if (mod.millivolts) speed += format(", %.2f V", mod.millivolts / 1000.0);
            f.push_back(Field{"Module", trim(bytesText(mod.sizeMB << 20) + " " + mod.type + " " + mod.form)});
            f.push_back(Field{"Speed", speed});
            f.push_back(Field{"Maker", mod.maker.empty() ? "Not given" : mod.maker});
            f.push_back(Field{"Part number", mod.part.empty() ? "Not given" : mod.part});
        }
        for (const Field& row : f) {
            fieldRow(row, x, top, kColumn, 112);
            top += kRow;
        }
    }
}

void Window::drawGraphics() {
    const std::vector<Gpu>& gpus = machine_.gpus;
    if (gpus.empty()) {
        band("No graphics adapter", "Windows reports only software rendering.");
        return;
    }
    const Gpu& g = gpus[gpu_];
    const bool inside = machine_.integrated(g);
    Box area = band(withoutMarks(g.name), inside ? "Built into the processor" : "Separate graphics chip");
    if (inside) {
        DieView view = {std::vector<double>(), std::vector<double>(), true, true};
        drawProcessor(paint_, area, machine_, view);
    } else {
        drawGraphicsChip(paint_, area, g);
    }
    if (gpus.size() > 1) selector("GPU", gpus.size(), gpu_, kGpu);
    GpuLive live = gpu_ < (int)live_.gpus.size() ? live_.gpus[gpu_] : GpuLive();
    float y = kBodyTop - 6;
    for (const Field& f : gpuFields(machine_, g, live)) {
        fieldRow(f, kX, y, kInner, 152);
        y += kRow;
    }
}

void Window::selector(const char* name, size_t count, int chosen, int firstCommand) {
    const BoardColors& c = boardColors();
    const float w = paint_.width(format("%s 1", name), kSilk) + 26;
    for (int i = 0; i < (int)count; i++) {
        Box b = {kX + i * (w + 6), kBand - 48, w, 28};
        if (b.right() > kX + kBandText) break;
        bool on = i == chosen;
        if (on || hover_ == firstCommand + i) paint_.fill(b, on ? c.silk : c.package, 4);
        if (!on) paint_.outline(b, c.edge, 4);
        paint_.text(format("%s %d", name, i + 1), b, kSilk, on ? c.onLit : c.silk, kCenter);
        hits_.push_back(Hit{b, firstCommand + i});
    }
}

void Window::drawStorage() {
    const Drive& d = machine_.drives[drive_];
    DriveHealth h = drive_ < (int)live_.drives.size() ? live_.drives[drive_] : DriveHealth();
    Box area = band(d.model, d.kind() + ", " + driveBytes(d.bytes));
    if (machine_.drives.size() > 1)
        selector("Drive", machine_.drives.size(), drive_, kDrive);
    else
        bandFacts({h.verdict, h.celsius > 0 ? degrees(h.celsius) : ""});
    drawDrive(paint_, area, d);

    float y = fieldGrid(driveFields(d, h), kBodyTop - 6) + 18;
    if (d.volumes.empty()) return;
    tableHead({"Volume", "Free", "Size"}, {300, kInner - 100, kInner}, y);
    y += 28;
    for (const Volume& v : d.volumes) {
        if (y + kRow > kHeight) break;
        paint_.text(v.name, {kX, y, 32, kRow}, kBody, theme_.ink);
        paint_.text(v.fileSystem, {kX + 36, y, 70, kRow}, kBody, theme_.muted);
        Box track = {kX + 112, y + 10, kInner - 112 - 200, 8};
        paint_.fill(track, theme_.track);
        if (v.total) {
            paint_.bar(track, 1 - double(v.free) / v.total, theme_.accent);
            paint_.text(bytesText(v.free), {kX, y, kInner - 100, kRow}, kBody, theme_.ink, kRight);
            paint_.text(bytesText(v.total), {kX, y, kInner, kRow}, kBody, theme_.muted, kRight);
        } else {
            paint_.text("Locked or not formatted", {kX, y, kInner, kRow}, kBody, theme_.muted, kRight);
        }
        paint_.hairline(kX, y + kRow + 0.5f, kX + kInner, y + kRow + 0.5f, theme_.line);
        y += kRow;
    }
}

void Window::drawBattery() {
    const Battery& b = machine_.batteries[battery_];
    BatteryLive live = battery_ < (int)live_.batteries.size() ? live_.batteries[battery_] : BatteryLive();
    Box area = band(live.known ? format("%.0f%%", live.charge * 100) : "...", batteryState(live));
    if (machine_.batteries.size() > 1)
        selector("Battery", machine_.batteries.size(), battery_, kBatteryAt);
    else
        bandFacts({b.chemistry, b.cycles ? format("%u cycles", b.cycles) : ""});
    ::drawBattery(paint_, area, b, live);

    float y = kBodyTop;
    struct {
        const char* label;
        double value;
    } rows[] = {{"Charge", live.charge}, {"Health", b.health()}};
    for (const auto& row : rows) {
        if (row.value <= 0) continue;
        paint_.text(row.label, {kX, y, 104, 30}, kBody, theme_.muted);
        Box track = {kX + 112, y + 8, kInner - 112 - 72, 14};
        paint_.fill(track, theme_.track);
        paint_.bar(track, row.value, theme_.accent);
        paint_.text(format("%.0f%%", row.value * 100), {kX, y, kInner, 30}, kReadout, theme_.ink, kRight);
        y += 34;
    }
    y = fieldGrid(batteryFields(b, live), y + 8) + 18;
    if (b.health() > 0)
        paint_.paragraph("Health is what the battery holds when full, compared with what it was made to hold. "
                         "It falls with every charge cycle and with heat.",
                         kX, y, 560, kBody, theme_.muted);
}

void Window::drawBench() {
    Box area = band("Benchmark", "Four seconds on one thread, then four seconds on all of them.");
    const BoardColors& c = boardColors();
    const int cores = (int)machine_.topology.cores.size();
    DieView view = {std::vector<double>(cores, 0.06), std::vector<double>(), machine_.hasIntegratedGpu(),
                    false};
    if (live_.benchRunning) {
        bool all = live_.benchProgress >= 0.5;
        for (int i = 0; i < cores; i++)
            if (all || i == live_.benchCore) view.level[i] = 1;
        Box track = {kX, kBand - 38, kBandText, 8};
        paint_.fill(track, c.off);
        paint_.bar(track, live_.benchProgress, c.gold);
        paint_.text(all ? "All threads" : "One thread", {kX, kBand - 66, kBandText, 22}, kBody, c.silk);
    } else {
        bandButton(live_.runs.empty() ? "Run benchmark" : "Run again", kRunBench);
    }
    drawProcessor(paint_, area, machine_, view);

    float y = kBodyTop;
    if (!live_.runs.empty()) {
        const BenchResult& r = live_.runs.back();
        struct {
            std::string label;
            double value;
        } rows[] = {{"One thread", r.single}, {format("%d threads", r.threads), r.multi}};
        for (const auto& row : rows) {
            paint_.text(row.label, {kX, y, 104, 30}, kBody, theme_.muted);
            paint_.bar({kX + 112, y + 8, kInner - 112 - 88, 14}, row.value / std::max(r.single, r.multi),
                       theme_.accent);
            paint_.text(format("%.0f", row.value), {kX, y, kInner, 30}, kReadout, theme_.ink, kRight);
            y += 34;
        }
        y += 14;
        const std::vector<float> ends = {100, kInner - 400, kInner - 270, kInner - 130, kInner};
        tableHead({"Run", "One thread", "All threads", "Ratio", "One-thread clock"}, ends, y);
        y += 28;
        for (size_t k = 0; k < live_.runs.size() && k < 5; k++) {
            size_t i = live_.runs.size() - 1 - k;
            const BenchResult& run = live_.runs[i];
            std::string cells[] = {format("%d", int(i + 1)), format("%.0f", run.single),
                                   format("%.0f", run.multi), format("%.2f", run.multi / run.single),
                                   mhz(run.singleMHz)};
            for (int j = 0; j < 5; j++)
                paint_.text(cells[j], {kX, y, ends[j], kRow}, kBody, k ? theme_.muted : theme_.ink,
                            j ? kRight : kLeft);
            paint_.hairline(kX, y + kRow + 0.5f, kX + kInner, y + kRow + 0.5f, theme_.line);
            y += kRow;
        }
        y += 18;
    }
    paint_.paragraph(
        "The score is the number of work units finished per second. A unit is a small Mandelbrot image "
        "and a sort of 512 numbers, so it covers floating point math and branches. Close other programs "
        "and plug in the charger for a fair result.",
        kX, y, 560, kBody, theme_.muted);
}

// The way to the values that need a driver. The page goes away once they are there.
void Window::drawMore() {
    const bool installed = PawnIo::installed(), elevated = PawnIo::elevated();
    Box area = band("More sensors", "Core voltage and memory timings, with a driver that you install yourself.");
    DieView view = {std::vector<double>(machine_.topology.cores.size(), 0.06), std::vector<double>(),
                    machine_.hasIntegratedGpu(), false};
    drawProcessor(paint_, area, machine_, view);
    const bool restart = installed && !elevated;
    bandButton(restart ? "Restart as administrator" : "Open pawnio.eu", restart ? kElevate : kGetDriver);

    float y = fieldGrid({{"PawnIO", installed ? "Installed" : "Not installed"},
                         {"Administrator", elevated ? "Yes" : "No"}},
                        kBodyTop - 6) + 18;
    const char* step =
        restart ? "PawnIO answers only to administrators, so chipu has to start again with those rights. Windows "
                  "will ask you to confirm."
        : installed ? "PawnIO is installed but did not answer. Install the latest version from pawnio.eu, then start "
                      "chipu again."
                    : "Only a kernel driver can read the registers that hold these values. chipu uses PawnIO, a "
                      "signed driver from pawnio.eu that is made by other people. Run its setup to the end, then come "
                      "back to this page for the last step.";
    y += paint_.paragraph(step, kX, y, 560, kBody, theme_.ink) + 12;
    paint_.paragraph("The voltage then appears on the Processor page and the timings on the Memory page. chipu reads "
                     "them and changes no setting. All other pages work without the driver.",
                     kX, y, 560, kBody, theme_.muted);
}

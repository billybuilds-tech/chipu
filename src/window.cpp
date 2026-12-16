#include "window.h"

#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "text.h"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

namespace {

const float kWidth = 680, kHeight = 640;
const float kMargin = 28;
const float kInner = kWidth - 2 * kMargin;
const float kTabs = 44, kFooter = 52;
const float kRow = 26;
const float kColumnGap = 28, kColumn = (kInner - kColumnGap) / 2;
const UINT kSampleMessage = WM_APP + 1;
const UINT_PTR kMessageTimer = 1;
const DWORD kStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;

const char* const kPageNames[] = {"CPU", "Clocks", "Board", "Memory", "Graphics", "Bench"};

float windowDpi(HWND w) {
    typedef UINT(WINAPI * Fn)(HWND);
    static Fn get = (Fn)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    if (get) return (float)get(w);
    HDC dc = GetDC(w);
    int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(w, dc);
    return (float)dpi;
}

std::string mhz(double v) { return v > 0 ? format("%.0f MHz", v) : "..."; }

double fastest(const std::vector<double>& v) {
    return v.empty() ? 0 : *std::max_element(v.begin(), v.end());
}

}  // namespace

Window::Window(const Machine& machine)
    : machine_(machine), hwnd_(NULL), dpi_(96), live_(), page_(kCpu), gpu_(0), hover_(-1),
      focus_(-1), mouseInside_(false), mouseX_(0), mouseY_(0) {}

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
    ShowWindow(hwnd_, SW_SHOWDEFAULT);
    return true;
}

// Sizes the window for its monitor. On a screen too small for the page at the
// chosen scaling, such as 1366 x 768 at 125%, the page is drawn smaller so that
// the footer stays in view.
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
            if (monitor_) live_ = monitor_->snapshot();
            InvalidateRect(hwnd_, NULL, FALSE);
            return 0;
        case WM_TIMER:
            KillTimer(hwnd_, kMessageTimer);
            message_.clear();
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
    page_ = (page + kPageCount) % kPageCount;
    InvalidateRect(hwnd_, NULL, FALSE);
}

bool Window::key(WPARAM code) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (ctrl && code == 'C') return run(kCopy), true;
    if (ctrl && code == 'S') return run(kSave), true;
    if (ctrl && code == VK_TAB) return showPage(page_ + (shift ? -1 : 1)), true;
    if (code >= '1' && code < '1' + kPageCount) return showPage(int(code - '1')), true;
    if (code == VK_RIGHT) return showPage(page_ + 1), true;
    if (code == VK_LEFT) return showPage(page_ - 1), true;
    if (code == VK_TAB && !hits_.empty()) {
        int n = (int)hits_.size(), at = shift ? 0 : -1;
        for (int i = 0; i < n; i++)
            if (hits_[i].command == focus_) at = i;
        focus_ = hits_[(at + (shift ? n - 1 : 1)) % n].command;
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
    if (command < kPageCount) showPage(command);
    else if (command == kCopy) copyReport();
    else if (command == kSave) saveReport();
    else if (command == kRunBench) monitor_->startBench(), live_ = monitor_->snapshot();
    else if (command >= kGpu) gpu_ = command - kGpu;
    InvalidateRect(hwnd_, NULL, FALSE);
}

std::string Window::report() {
    return makeReport(machine_, live_.coreMHz, live_.tscMHz, live_.benchDone ? &live_.bench : NULL);
}

void Window::say(const std::string& message) {
    message_ = message;
    SetTimer(hwnd_, kMessageTimer, 3000, NULL);
    InvalidateRect(hwnd_, NULL, FALSE);
}

void Window::copyReport() {
    std::wstring w = widen(report());
    size_t bytes = (w.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem || !OpenClipboard(hwnd_)) {
        if (mem) GlobalFree(mem);
        return say("The clipboard is busy. Try again.");
    }
    memcpy(GlobalLock(mem), w.c_str(), bytes);
    GlobalUnlock(mem);
    EmptyClipboard();
    bool ok = SetClipboardData(CF_UNICODETEXT, mem) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(mem);
    say(ok ? "Report copied" : "The report could not be copied.");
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

void Window::paint() {
    if (!paint_.begin(hwnd_, dpi_, theme_)) return;
    hits_.clear();
    drawTabs();
    switch (page_) {
        case kCpu: drawCpu(); break;
        case kClocks: drawClocks(); break;
        case kBoard: drawBoard(); break;
        case kMemory: drawMemory(); break;
        case kGraphics: drawGraphics(); break;
        case kBench: drawBench(); break;
    }
    drawFooter();
    for (const Hit& h : hits_)
        if (h.command == focus_) paint_.outline(h.box, theme_.ink, 4, 2);
    paint_.end();
}

void Window::drawTabs() {
    float x = kMargin - 12;
    for (int i = 0; i < kPageCount; i++) {
        bool active = i == page_;
        Box b = {x, 0, paint_.width(kPageNames[i], kStrong) + 24, kTabs};
        if (hover_ == i && !active) paint_.fill({b.x, b.y + 8, b.w, b.h - 16}, theme_.hover, 4);
        paint_.text(kPageNames[i], b, active ? kStrong : kBody, active ? theme_.ink : theme_.muted,
                    kCenter);
        if (active) paint_.fill({b.x + 12, kTabs - 2, b.w - 24, 2}, theme_.accent);
        hits_.push_back(Hit{b, i});
        x += b.w;
    }
    paint_.hairline(0, kTabs + 0.5f, kWidth, kTabs + 0.5f, theme_.line);
}

void Window::drawFooter() {
    float top = kHeight - kFooter;
    paint_.hairline(0, top + 0.5f, kWidth, top + 0.5f, theme_.line);
    Box save = {kWidth - kMargin - 104, top + 11, 104, 30};
    Box copy = {save.x - 8 - 104, top + 11, 104, 30};
    button("Copy report", copy, kCopy, false);
    button("Save report", save, kSave, false);
    paint_.text(message_.empty() ? "chipu " CHIPU_VERSION : message_,
                {kMargin, top, copy.x - kMargin - 12, kFooter}, kSmall,
                message_.empty() ? theme_.muted : theme_.ink);
}

void Window::button(const std::string& label, const Box& b, int command, bool primary) {
    if (primary) {
        paint_.fill(b, theme_.accent, 4);
    } else {
        if (hover_ == command) paint_.fill(b, theme_.hover, 4);
        paint_.outline(b, theme_.line, 4);
    }
    paint_.text(label, b, primary ? kStrong : kBody, primary ? theme_.onAccent : theme_.ink, kCenter);
    hits_.push_back(Hit{b, command});
}

float Window::heading(const std::string& title, const std::string& subtitle) {
    paint_.text(title, {kMargin, kTabs + 20, kInner, 34}, kTitle, theme_.ink);
    paint_.text(subtitle, {kMargin, kTabs + 54, kInner, 20}, kBody, theme_.muted);
    return kTabs + 90;
}

float Window::sectionTitle(const std::string& s, float x, float y, float w) {
    paint_.text(s, {x, y, w, 22}, kStrong, theme_.ink);
    paint_.hairline(x, y + 25.5f, x + w, y + 25.5f, theme_.line);
    return y + 30;
}

void Window::fieldRow(const Field& f, float x, float y, float w, float labelWidth) {
    paint_.text(f.label, {x, y, labelWidth - 8, kRow}, kBody, theme_.muted);
    paint_.text(f.value, {x + labelWidth, y, w - labelWidth, kRow}, kBody, theme_.ink);
}

float Window::fieldGrid(const std::vector<Field>& f, float y) {
    size_t rows = (f.size() + 1) / 2;
    for (size_t i = 0; i < f.size(); i++) {
        float x = kMargin + (i / rows) * (kColumn + kColumnGap);
        fieldRow(f[i], x, y + (i % rows) * kRow, kColumn, 104);
    }
    return y + rows * kRow;
}

void Window::drawCpu() {
    const CpuIdentity& c = machine_.cpu;
    float y = heading(c.name, c.brand);
    y = fieldGrid(processorFields(machine_), y) + 3;

    paint_.text("Instructions", {kMargin, y, 96, 20}, kBody, theme_.muted);
    y += paint_.paragraph(join(c.features, ", "), kMargin + 104, y, kInner - 104, kBody, theme_.ink);
    y += 18;

    double core = fastest(live_.coreMHz);
    BusEstimate bus = estimateBus(core);
    float left = sectionTitle("Clocks, fastest core", kMargin, y, kColumn);
    Field clocks[] = {
        {"Core speed", mhz(core)},
        {"Multiplier",
         core > 0 ? format("x %.*f", bus.fromMeasurement ? 0 : 1, bus.multiplier) : "..."},
        {"Bus speed", core <= 0             ? "..."
                      : bus.fromMeasurement ? format("%.2f MHz", bus.busMHz)
                                            : "100 MHz (nominal)"},
        {"TSC", live_.tscMHz > 0 ? format("%.2f MHz", live_.tscMHz) : "..."},
    };
    for (const Field& f : clocks) {
        fieldRow(f, kMargin, left, kColumn, 104);
        left += kRow;
    }

    float right = kMargin + kColumn + kColumnGap;
    float cy = sectionTitle("Caches", right, y, kColumn);
    for (const Cache& k : machine_.topology.caches) {
        if (cy + kRow > kHeight - kFooter) break;
        fieldRow(Field{cacheLabel(k), cacheSize(k)}, right, cy, kColumn, 104);
        paint_.text(cacheWays(k), {right, cy, kColumn, kRow}, kBody, theme_.muted, kRight);
        cy += kRow;
    }
}

// Top of the clock axes: the highest clock the firmware claims, or more when a
// core has been faster than that.
double Window::clockScale() const {
    double top = fastest(live_.coreMHz);
    for (const Reading& r : live_.history) top = std::max(top, r.mhz);
    int claimed = machine_.smbios.cpuMaxMHz;
    if (claimed >= 1000 && claimed <= 7000) top = std::max(top, (double)claimed);
    return std::ceil(std::max(top, 1000.0) / 500) * 500;
}

void Window::drawClocks() {
    double core = fastest(live_.coreMHz);
    BusEstimate bus = estimateBus(core);
    std::string sub = "Fastest core";
    if (core > 0 && bus.fromMeasurement) sub += format(", %.0f x %.2f MHz", bus.multiplier, bus.busMHz);
    float y = heading(mhz(core), sub);

    const size_t total = machine_.topology.cores.size(), kShown = 36;
    const int n = (int)std::min(total, kShown);
    const int perColumn = n <= 8 ? std::max(n, 1) : 9;
    const int columns = std::max(1, (n + perColumn - 1) / perColumn);
    const bool tight = columns > 3;
    const float gap = 24, w = (kInner - gap * (columns - 1)) / columns;
    const float labelWidth = machine_.topology.hybrid() ? 68 : 58, valueWidth = tight ? 38 : 66;
    const double top = clockScale();
    for (int i = 0; i < n; i++) {
        float x = kMargin + (i / perColumn) * (w + gap), rowY = y + (i % perColumn) * 22;
        double v = i < (int)live_.coreMHz.size() ? live_.coreMHz[i] : 0;
        paint_.text(machine_.coreName(i), {x, rowY, labelWidth, 22}, kBody, theme_.muted);
        Box track = {x + labelWidth, rowY + 7, w - labelWidth - valueWidth, 8};
        paint_.fill(track, theme_.track);
        paint_.bar(track, v / top, theme_.accent);
        paint_.text(tight ? format("%.0f", v) : mhz(v), {x, rowY, w, 22}, kBody, theme_.ink, kRight);
    }
    y += perColumn * 22 + 6;
    if (total > kShown) {
        paint_.text(format("%d more cores are in the report", int(total - kShown)),
                    {kMargin, y, kInner, 20}, kSmall, theme_.muted);
        y += 20;
    }
    y = sectionTitle("Fastest core, last 60 seconds", kMargin, y + 12, kInner) + 10;
    clockHistory({kMargin, y, kInner, kHeight - kFooter - y - 12});
}

void Window::clockHistory(const Box& area) {
    const std::vector<Reading>& h = live_.history;
    const double step = clockScale() > 3000 ? 1000 : 500;
    const double top = std::ceil(clockScale() / step) * step;

    Box plot = {area.x + 44, area.y + 8, area.w - 44 - 8, area.h - 32};
    for (double v = 0; v <= top + 1; v += step) {
        float y = std::floor(float(plot.bottom() - plot.h * v / top)) + 0.5f;
        paint_.hairline(plot.x, y, plot.right(), y, theme_.line);
        std::string label = format("%d", int(v));
        if (v >= 1000) label.insert(1, ",");
        paint_.text(label, {area.x, y - 9, 36, 18}, kSmall, theme_.muted, kRight);
    }
    Box axis = {plot.x, plot.bottom() + 5, plot.w, 18};
    paint_.text("60 s ago", axis, kSmall, theme_.muted);
    paint_.text("now", axis, kSmall, theme_.muted, kRight);
    if (h.empty()) return;

    // Nothing is sampled while the benchmark runs or the window is minimized, so
    // the line breaks there instead of bridging the gap.
    const ULONGLONG now = h.back().at;
    std::vector<D2D1_POINT_2F> p, stretch;
    for (size_t i = 0; i < h.size(); i++) {
        if (i && h[i].at - h[i - 1].at > 3000) {
            paint_.polyline(stretch, theme_.accent, plot.bottom());
            stretch.clear();
        }
        D2D1_POINT_2F q;
        q.x = plot.right() - float(now - h[i].at) / Monitor::kHistoryMs * plot.w;
        q.y = float(plot.bottom() - plot.h * h[i].mhz / top);
        p.push_back(q);
        stretch.push_back(q);
    }
    paint_.polyline(stretch, theme_.accent, plot.bottom());

    bool reading = mouseInside_ && plot.contains(mouseX_, mouseY_) && mouseX_ >= p[0].x - 6;
    if (!reading) {
        paint_.dot(p.back().x, p.back().y, 4, theme_.accent);
        return;
    }
    size_t at = 0;
    for (size_t i = 1; i < p.size(); i++)
        if (std::fabs(p[i].x - mouseX_) < std::fabs(p[at].x - mouseX_)) at = i;
    paint_.hairline(p[at].x, plot.y, p[at].x, plot.bottom(), theme_.muted);
    paint_.dot(p[at].x, p[at].y, 4, theme_.accent);
    int ago = int((now - h[at].at + 500) / 1000);
    std::string label = mhz(h[at].mhz) + (ago ? format(", %d s ago", ago) : ", now");
    float w = paint_.width(label, kSmall) + 16;
    float x = p[at].x + 10 + w > plot.right() ? p[at].x - 10 - w : p[at].x + 10;
    Box tip = {x, plot.y + 4, w, 24};
    paint_.fill(tip, theme_.surface, 4);
    paint_.outline(tip, theme_.line, 4);
    paint_.text(label, tip, kSmall, theme_.ink, kCenter);
}

void Window::drawBoard() {
    float y = heading(boardTitle(machine_), "System and motherboard");
    for (const Field& f : boardFields(machine_)) {
        fieldRow(f, kMargin, y, kInner, 120);
        y += kRow;
    }
    std::vector<const PciDevice*> linked = machine_.linkedDevices();
    if (linked.empty()) return;
    y = sectionTitle("PCI Express links in use", kMargin, y + 16, kInner);
    for (const PciDevice* d : linked) {
        if (y + kRow > kHeight - kFooter) break;
        std::string now = linkText(d->linkGen, d->linkWidth);
        std::string max = linkText(d->maxLinkGen, d->maxLinkWidth);
        paint_.text(withoutMarks(d->name), {kMargin, y, kInner - 230, kRow}, kBody, theme_.ink);
        paint_.text(now == max || max.empty() ? now : now + ", supports " + max,
                    {kMargin + kInner - 220, y, 220, kRow}, kBody, theme_.muted, kRight);
        y += kRow;
    }
}

void Window::drawMemory() {
    float y = heading(memoryTitle(machine_), memorySummary(machine_));
    paint_.text("In use", {kMargin, y, 96, 22}, kBody, theme_.muted);
    Box track = {kMargin + 104, y + 7, kInner - 104 - 120, 8};
    paint_.fill(track, theme_.track);
    if (machine_.usableRam && live_.freeRam) {
        double used = 1 - double(live_.freeRam) / machine_.usableRam;
        double gb = machine_.usableRam / 1073741824.0;
        paint_.bar(track, used, theme_.accent);
        paint_.text(format("%.1f of %.1f GB", used * gb, gb), {kMargin, y, kInner, 22}, kBody,
                    theme_.ink, kRight);
    }
    y += 40;
    for (const MemoryModule& mod : machine_.smbios.modules) {
        if (y + 30 + 3 * kRow > kHeight - kFooter) {
            paint_.text("More slots are in the report", {kMargin, y, kInner, 20}, kSmall, theme_.muted);
            break;
        }
        std::string slot = mod.slot.empty() ? "Slot" : mod.slot;
        if (!mod.bank.empty() && mod.bank != mod.slot) slot += ", " + mod.bank;
        y = sectionTitle(slot, kMargin, y, kInner);
        std::vector<Field> f;
        if (!mod.sizeMB) {
            f.push_back(Field{"Module", "Empty"});
        } else {
            f.push_back(Field{"Size", bytesText(mod.sizeMB << 20)});
            f.push_back(Field{"Type", trim(mod.type + " " + mod.form)});
            f.push_back(Field{"Speed", moduleSpeed(mod)});
            f.push_back(Field{"Maker", mod.maker.empty() ? "Not given" : mod.maker});
            f.push_back(Field{"Part number", mod.part.empty() ? "Not given" : mod.part});
            f.push_back(Field{"Voltage", mod.millivolts ? format("%.2f V", mod.millivolts / 1000.0)
                                                        : "Not given"});
        }
        y = fieldGrid(f, y) + 14;
    }
}

void Window::drawGraphics() {
    const std::vector<Gpu>& gpus = machine_.gpus;
    if (gpus.empty()) {
        heading("No graphics adapter", "Windows reports only software rendering.");
        return;
    }
    const Gpu& g = gpus[gpu_];
    float y = heading(withoutMarks(g.name), format("Adapter %d of %d", gpu_ + 1, (int)gpus.size()));
    if (gpus.size() > 1) {
        float x = kMargin;
        for (size_t i = 0; i < gpus.size() && i < 4; i++) {
            button(format("GPU %d", (int)i + 1), {x, y, 72, 28}, kGpu + (int)i, (int)i == gpu_);
            x += 80;
        }
        y += 44;
    }
    GpuLive live = gpu_ < (int)live_.gpus.size() ? live_.gpus[gpu_] : GpuLive();
    for (const Field& f : gpuFields(machine_, g, live)) {
        fieldRow(f, kMargin, y, kInner, 144);
        y += kRow;
    }
}

void Window::drawBench() {
    float y = heading("Benchmark", "Four seconds on one thread, then four seconds on all of them.");
    if (live_.benchRunning) {
        Box track = {kMargin, y + 13, kInner - 120, 8};
        paint_.fill(track, theme_.track);
        paint_.bar(track, live_.benchProgress, theme_.accent);
        paint_.text(live_.benchProgress < 0.5 ? "One thread" : "All threads", {kMargin, y, kInner, 34},
                    kBody, theme_.ink, kRight);
    } else {
        button(live_.benchDone ? "Run again" : "Run benchmark", {kMargin, y, 132, 34}, kRunBench, true);
    }
    y += 58;
    if (!live_.benchDone) {
        paint_.paragraph(
            "The score is the number of work units finished per second. A unit is a small Mandelbrot "
            "image and a sort of 512 numbers, so it covers floating point math and branches. Close "
            "other programs and plug in the charger for a fair result.",
            kMargin, y, 520, kBody, theme_.muted);
        return;
    }
    const BenchResult& r = live_.bench;
    struct {
        std::string label;
        double value;
    } rows[] = {{"One thread", r.single}, {format("%d threads", r.threads), r.multi}};
    for (const auto& row : rows) {
        paint_.text(row.label, {kMargin, y, 96, 28}, kBody, theme_.muted);
        paint_.bar({kMargin + 104, y + 8, kInner - 104 - 80, 12}, row.value / std::max(r.single, r.multi),
                   theme_.accent);
        paint_.text(format("%.0f", row.value), {kMargin, y, kInner, 28}, kStrong, theme_.ink, kRight);
        y += 32;
    }
    y = sectionTitle("Details", kMargin, y + 20, kInner);
    fieldRow(Field{"All threads against one", format("%.2f times as much work", r.multi / r.single)},
             kMargin, y, kInner, 176);
    fieldRow(Field{"Clock on one thread", mhz(r.singleMHz)}, kMargin, y + kRow, kInner, 176);
}

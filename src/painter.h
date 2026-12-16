// A thin layer over Direct2D and DirectWrite. Coordinates are in
// device-independent pixels, so the pages never deal with DPI.
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <string>
#include <vector>

struct Box {
    float x, y, w, h;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool contains(float px, float py) const {
        return px >= x && px < right() && py >= y && py < bottom();
    }
};

struct Theme {
    bool dark;
    D2D1_COLOR_F surface, ink, muted, line, track, hover, accent, onAccent;
};

Theme systemTheme();

enum Font { kTitle, kBody, kStrong, kSmall, kFontCount };
enum Align { kLeft, kRight, kCenter };

class Painter {
public:
    Painter();
    ~Painter();

    bool begin(HWND window, float dpi, const Theme& theme);  // false: nothing to draw on
    void end();
    void resize(HWND window);

    // One line, centered vertically in the box and cut with an ellipsis.
    void text(const std::string& s, const Box& b, Font f, const D2D1_COLOR_F& c, Align a = kLeft);
    // Wrapped text; returns the height used.
    float paragraph(const std::string& s, float x, float y, float w, Font f, const D2D1_COLOR_F& c);
    float width(const std::string& s, Font f);
    void fill(const Box& b, const D2D1_COLOR_F& c, float radius = 0);
    void outline(const Box& b, const D2D1_COLOR_F& c, float radius, float stroke = 1);
    void hairline(float x1, float y1, float x2, float y2, const D2D1_COLOR_F& c);
    // Rounded at the data end, square at the baseline.
    void bar(const Box& track, double fraction, const D2D1_COLOR_F& c);
    void polyline(const std::vector<D2D1_POINT_2F>& points, const D2D1_COLOR_F& c, float baseline);
    void dot(float x, float y, float radius, const D2D1_COLOR_F& c);

private:
    IDWriteTextLayout* layout(const std::string& s, Font f, float w, float h);
    ID2D1SolidColorBrush* brush(const D2D1_COLOR_F& c);
    void dropTarget();

    ID2D1Factory* d2d_;
    IDWriteFactory* dwrite_;
    IDWriteTextFormat* fonts_[kFontCount];
    ID2D1HwndRenderTarget* target_;
    ID2D1SolidColorBrush* brush_;
    ID2D1StrokeStyle* round_;
    Theme theme_;
};

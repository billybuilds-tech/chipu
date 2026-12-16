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
    COLORREF caption;
    D2D1_COLOR_F surface, rail, ink, muted, line, track, hover, selected, accent;
};

Theme systemTheme();

// Titles and everything printed on the hardware drawings use Bahnschrift, the
// rest uses Segoe UI. Both come with Windows, as do the icons.
enum Font { kTitle, kLongTitle, kReadout, kSilk, kBody, kStrong, kSmall, kIcon, kFontCount };
enum Align { kLeft, kRight, kCenter };

class Painter {
public:
    Painter();
    ~Painter();

    bool begin(HWND window, float dpi, const Theme& theme);  // false: nothing to draw on
    void end();
    void resize(HWND window);
    void clip(const Box& b);
    void unclip();

    // One line, centered vertically in the box and cut with an ellipsis.
    void text(const std::string& s, const Box& b, Font f, const D2D1_COLOR_F& c, Align a = kLeft);
    // Wrapped text, cut after maxLines; returns the height used.
    float paragraph(const std::string& s, float x, float y, float w, Font f, const D2D1_COLOR_F& c,
                    float lineHeight = 20, int maxLines = 20);
    void icon(wchar_t glyph, const Box& b, const D2D1_COLOR_F& c);
    float width(const std::string& s, Font f);

    void fill(const Box& b, const D2D1_COLOR_F& c, float radius = 0);
    void outline(const Box& b, const D2D1_COLOR_F& c, float radius, float stroke = 1);
    void hairline(float x1, float y1, float x2, float y2, const D2D1_COLOR_F& c);
    void trace(const std::vector<D2D1_POINT_2F>& points, const D2D1_COLOR_F& c, float stroke);
    void polygon(const std::vector<D2D1_POINT_2F>& points, const D2D1_COLOR_F& c);
    // Rounded at the data end, square at the baseline.
    void bar(const Box& track, double fraction, const D2D1_COLOR_F& c);
    void dot(float x, float y, float radius, const D2D1_COLOR_F& c, const D2D1_COLOR_F& ring);

private:
    IDWriteTextLayout* layout(const std::wstring& s, Font f, float w, float h);
    ID2D1SolidColorBrush* brush(const D2D1_COLOR_F& c);
    ID2D1PathGeometry* path(const std::vector<D2D1_POINT_2F>& points, bool closed);
    void dropTarget();

    ID2D1Factory* d2d_;
    IDWriteFactory* dwrite_;
    IDWriteTextFormat* fonts_[kFontCount];
    ID2D1HwndRenderTarget* target_;
    ID2D1SolidColorBrush* brush_;
    ID2D1StrokeStyle* round_;
};

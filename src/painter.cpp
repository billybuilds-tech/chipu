#include "painter.h"

#include <d2d1helper.h>

#include <algorithm>

#include "text.h"

static D2D1_COLOR_F rgb(unsigned hex) { return D2D1::ColorF(hex); }

Theme systemTheme() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, NULL, &light, &size);
    Theme t;
    t.dark = !light;
    if (light) {
        t.surface = rgb(0xFFFFFF);
        t.ink = rgb(0x14191C);
        t.muted = rgb(0x586269);
        t.line = rgb(0xDDE2E5);
        t.track = rgb(0xECF0F1);
        t.hover = rgb(0xF1F4F5);
        t.accent = rgb(0x0B7A55);
        t.onAccent = rgb(0xFFFFFF);
    } else {
        t.surface = rgb(0x15191B);
        t.ink = rgb(0xE9EDEF);
        t.muted = rgb(0x9DA8AE);
        t.line = rgb(0x2C3337);
        t.track = rgb(0x23292C);
        t.hover = rgb(0x1F2528);
        t.accent = rgb(0x2FA377);
        t.onAccent = rgb(0x0A1410);
    }
    return t;
}

template <typename T>
static void release(T*& p) {
    if (p) p->Release();
    p = NULL;
}

// DWRITE_TEXT_METRICS lacks its last field, lineCount, in the MinGW-w64 headers
// that came with GCC 4.9. Windows writes that field anyway, so it needs room.
static DWRITE_TEXT_METRICS measure(IDWriteTextLayout* l) {
    struct {
        DWRITE_TEXT_METRICS m;
        UINT32 room;
    } padded;
    l->GetMetrics(&padded.m);
    return padded.m;
}

Painter::Painter() : d2d_(NULL), dwrite_(NULL), target_(NULL), brush_(NULL), round_(NULL) {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), NULL, (void**)&d2d_);
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dwrite_);
    struct {
        float size;
        DWRITE_FONT_WEIGHT weight;
    } spec[kFontCount] = {
        {24, DWRITE_FONT_WEIGHT_SEMI_BOLD},
        {13, DWRITE_FONT_WEIGHT_NORMAL},
        {13, DWRITE_FONT_WEIGHT_SEMI_BOLD},
        {12, DWRITE_FONT_WEIGHT_NORMAL},
    };
    for (int i = 0; i < kFontCount; i++) {
        fonts_[i] = NULL;
        dwrite_->CreateTextFormat(L"Segoe UI", NULL, spec[i].weight, DWRITE_FONT_STYLE_NORMAL,
                                  DWRITE_FONT_STRETCH_NORMAL, spec[i].size, L"en-us", &fonts_[i]);
    }
    D2D1_STROKE_STYLE_PROPERTIES round = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2d_->CreateStrokeStyle(&round, NULL, 0, &round_);
}

Painter::~Painter() {
    dropTarget();
    for (IDWriteTextFormat*& f : fonts_) release(f);
    release(round_);
    release(dwrite_);
    release(d2d_);
}

void Painter::dropTarget() {
    release(brush_);
    release(target_);
}

bool Painter::begin(HWND window, float dpi, const Theme& theme) {
    theme_ = theme;
    if (!target_) {
        RECT r;
        GetClientRect(window, &r);
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
        D2D1_HWND_RENDER_TARGET_PROPERTIES hwnd =
            D2D1::HwndRenderTargetProperties(window, D2D1::SizeU(r.right, r.bottom));
        if (FAILED(d2d_->CreateHwndRenderTarget(&props, &hwnd, &target_))) return false;
        D2D1_BRUSH_PROPERTIES opaque = D2D1::BrushProperties();
        target_->CreateSolidColorBrush(&theme.ink, &opaque, &brush_);
    }
    target_->SetDpi(dpi, dpi);
    target_->BeginDraw();
    target_->Clear(&theme.surface);
    return true;
}

void Painter::end() {
    // The target is lost when the display driver restarts; the next frame
    // builds a new one.
    if (target_->EndDraw(NULL, NULL) == (HRESULT)D2DERR_RECREATE_TARGET) dropTarget();
}

void Painter::resize(HWND window) {
    if (!target_) return;
    RECT r;
    GetClientRect(window, &r);
    D2D1_SIZE_U size = D2D1::SizeU(r.right, r.bottom);
    if (FAILED(target_->Resize(&size))) dropTarget();
}

ID2D1SolidColorBrush* Painter::brush(const D2D1_COLOR_F& c) {
    brush_->SetColor(&c);
    return brush_;
}

IDWriteTextLayout* Painter::layout(const std::string& s, Font f, float w, float h) {
    std::wstring wide = widen(s);
    IDWriteTextLayout* l = NULL;
    dwrite_->CreateTextLayout(wide.c_str(), (UINT32)wide.size(), fonts_[f], w, h, &l);
    return l;
}

void Painter::text(const std::string& s, const Box& b, Font f, const D2D1_COLOR_F& c, Align a) {
    if (s.empty() || b.w <= 0) return;
    IDWriteTextLayout* l = layout(s, f, b.w, b.h);
    if (!l) return;
    l->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    l->SetTextAlignment(a == kLeft    ? DWRITE_TEXT_ALIGNMENT_LEADING
                        : a == kRight ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                      : DWRITE_TEXT_ALIGNMENT_CENTER);
    IDWriteInlineObject* dots = NULL;
    if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(fonts_[f], &dots))) {
        DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        l->SetTrimming(&trim, dots);
    }
    target_->DrawTextLayout(D2D1::Point2F(b.x, b.y), l, brush(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    release(dots);
    l->Release();
}

float Painter::paragraph(const std::string& s, float x, float y, float w, Font f,
                         const D2D1_COLOR_F& c) {
    IDWriteTextLayout* l = layout(s, f, w, 1000);
    if (!l) return 0;
    l->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 20, 15);
    float height = measure(l).height;
    target_->DrawTextLayout(D2D1::Point2F(x, y), l, brush(c), D2D1_DRAW_TEXT_OPTIONS_NONE);
    l->Release();
    return height;
}

float Painter::width(const std::string& s, Font f) {
    IDWriteTextLayout* l = layout(s, f, 10000, 100);
    if (!l) return 0;
    float w = measure(l).width;
    l->Release();
    return w;
}

static D2D1_RECT_F rect(const Box& b) { return D2D1::RectF(b.x, b.y, b.right(), b.bottom()); }

void Painter::fill(const Box& b, const D2D1_COLOR_F& c, float radius) {
    D2D1_ROUNDED_RECT r = D2D1::RoundedRect(rect(b), radius, radius);
    target_->FillRoundedRectangle(&r, brush(c));
}

void Painter::outline(const Box& b, const D2D1_COLOR_F& c, float radius, float stroke) {
    Box in = {b.x + stroke / 2, b.y + stroke / 2, b.w - stroke, b.h - stroke};
    D2D1_ROUNDED_RECT r = D2D1::RoundedRect(rect(in), radius, radius);
    target_->DrawRoundedRectangle(&r, brush(c), stroke, NULL);
}

void Painter::hairline(float x1, float y1, float x2, float y2, const D2D1_COLOR_F& c) {
    target_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush(c), 1, NULL);
}

void Painter::bar(const Box& track, double fraction, const D2D1_COLOR_F& c) {
    float w = float(track.w * std::min(1.0, std::max(0.0, fraction)));
    if (w <= 0) return;
    fill({track.x, track.y, w, track.h}, c, 4);
    fill({track.x, track.y, std::min(w, 4.f), track.h}, c);
}

void Painter::polyline(const std::vector<D2D1_POINT_2F>& p, const D2D1_COLOR_F& c, float baseline) {
    if (p.size() < 2) return;
    for (int pass = 0; pass < 2; pass++) {  // the wash under the line, then the line
        bool wash = pass == 0;
        ID2D1PathGeometry* path = NULL;
        ID2D1GeometrySink* sink = NULL;
        if (FAILED(d2d_->CreatePathGeometry(&path))) return;
        if (SUCCEEDED(path->Open(&sink))) {
            if (wash) {
                sink->BeginFigure(D2D1::Point2F(p[0].x, baseline), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(p[0]);
            } else {
                sink->BeginFigure(p[0], D2D1_FIGURE_BEGIN_HOLLOW);
            }
            sink->AddLines(&p[1], (UINT32)p.size() - 1);
            if (wash) sink->AddLine(D2D1::Point2F(p.back().x, baseline));
            sink->EndFigure(wash ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
            sink->Close();
            sink->Release();
            if (wash) {
                D2D1_COLOR_F light = c;
                light.a = 0.1f;
                target_->FillGeometry(path, brush(light), NULL);
            } else {
                target_->DrawGeometry(path, brush(c), 2, round_);
            }
        }
        path->Release();
    }
}

void Painter::dot(float x, float y, float radius, const D2D1_COLOR_F& c) {
    D2D1_ELLIPSE ring = D2D1::Ellipse(D2D1::Point2F(x, y), radius + 2, radius + 2);
    target_->FillEllipse(&ring, brush(theme_.surface));
    D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F(x, y), radius, radius);
    target_->FillEllipse(&e, brush(c));
}

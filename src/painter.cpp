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
        t.caption = RGB(0xF0, 0xF4, 0xF2);
        t.surface = rgb(0xFFFFFF);
        t.rail = rgb(0xF0F4F2);
        t.ink = rgb(0x12201A);
        t.muted = rgb(0x55645D);
        t.line = rgb(0xE1E8E4);
        t.track = rgb(0xE6ECE9);
        t.hover = rgb(0xF3F7F5);
        t.selected = rgb(0xDCE7E1);
        t.accent = rgb(0x0B7A55);
    } else {
        t.caption = RGB(0x0E, 0x13, 0x11);
        t.surface = rgb(0x151B18);
        t.rail = rgb(0x0E1311);
        t.ink = rgb(0xE8EFEB);
        t.muted = rgb(0x9BABA3);
        t.line = rgb(0x262F2B);
        t.track = rgb(0x252E2A);
        t.hover = rgb(0x1C2420);
        t.selected = rgb(0x212B26);
        t.accent = rgb(0x2FA377);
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
        const wchar_t* family;
        float size;
        DWRITE_FONT_WEIGHT weight;
    } spec[kFontCount] = {
        {L"Bahnschrift", 27, DWRITE_FONT_WEIGHT_SEMI_BOLD},
        {L"Bahnschrift", 21, DWRITE_FONT_WEIGHT_SEMI_BOLD},
        {L"Bahnschrift", 18, DWRITE_FONT_WEIGHT_SEMI_BOLD},
        {L"Bahnschrift", 12, DWRITE_FONT_WEIGHT_NORMAL},
        {L"Segoe UI", 13, DWRITE_FONT_WEIGHT_NORMAL},
        {L"Segoe UI", 13, DWRITE_FONT_WEIGHT_SEMI_BOLD},
        {L"Segoe UI", 12, DWRITE_FONT_WEIGHT_NORMAL},
        {L"Segoe MDL2 Assets", 16, DWRITE_FONT_WEIGHT_NORMAL},
    };
    for (int i = 0; i < kFontCount; i++) {
        fonts_[i] = NULL;
        dwrite_->CreateTextFormat(spec[i].family, NULL, spec[i].weight, DWRITE_FONT_STYLE_NORMAL,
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

void Painter::clip(const Box& b) {
    D2D1_RECT_F r = D2D1::RectF(b.x, b.y, b.right(), b.bottom());
    target_->PushAxisAlignedClip(&r, D2D1_ANTIALIAS_MODE_ALIASED);
}

void Painter::unclip() { target_->PopAxisAlignedClip(); }

ID2D1SolidColorBrush* Painter::brush(const D2D1_COLOR_F& c) {
    brush_->SetColor(&c);
    return brush_;
}

IDWriteTextLayout* Painter::layout(const std::wstring& s, Font f, float w, float h) {
    IDWriteTextLayout* l = NULL;
    dwrite_->CreateTextLayout(s.c_str(), (UINT32)s.size(), fonts_[f], w, h, &l);
    return l;
}

void Painter::text(const std::string& s, const Box& b, Font f, const D2D1_COLOR_F& c, Align a) {
    if (s.empty() || b.w <= 0) return;
    IDWriteTextLayout* l = layout(widen(s), f, b.w, b.h);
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
                         const D2D1_COLOR_F& c, float lineHeight, int maxLines) {
    IDWriteTextLayout* l = layout(widen(s), f, w, lineHeight * maxLines);
    if (!l) return 0;
    l->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, lineHeight, lineHeight * 0.78f);
    IDWriteInlineObject* dots = NULL;
    if (SUCCEEDED(dwrite_->CreateEllipsisTrimmingSign(fonts_[f], &dots))) {
        DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        l->SetTrimming(&trim, dots);
    }
    float height = std::min(measure(l).height, lineHeight * maxLines);
    target_->DrawTextLayout(D2D1::Point2F(x, y), l, brush(c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    release(dots);
    l->Release();
    return height;
}

void Painter::icon(wchar_t glyph, const Box& b, const D2D1_COLOR_F& c) {
    IDWriteTextLayout* l = layout(std::wstring(1, glyph), kIcon, b.w, b.h);
    if (!l) return;
    l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    l->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    target_->DrawTextLayout(D2D1::Point2F(b.x, b.y), l, brush(c), D2D1_DRAW_TEXT_OPTIONS_NONE);
    l->Release();
}

float Painter::width(const std::string& s, Font f) {
    IDWriteTextLayout* l = layout(widen(s), f, 10000, 100);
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

ID2D1PathGeometry* Painter::path(const std::vector<D2D1_POINT_2F>& p, bool closed) {
    ID2D1PathGeometry* geometry = NULL;
    ID2D1GeometrySink* sink = NULL;
    if (p.size() < 2 || FAILED(d2d_->CreatePathGeometry(&geometry))) return NULL;
    if (FAILED(geometry->Open(&sink))) {
        release(geometry);
        return NULL;
    }
    sink->BeginFigure(p[0], closed ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLines(&p[1], (UINT32)p.size() - 1);
    sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    sink->Close();
    sink->Release();
    return geometry;
}

void Painter::trace(const std::vector<D2D1_POINT_2F>& p, const D2D1_COLOR_F& c, float stroke) {
    ID2D1PathGeometry* g = path(p, false);
    if (!g) return;
    target_->DrawGeometry(g, brush(c), stroke, round_);
    g->Release();
}

void Painter::polygon(const std::vector<D2D1_POINT_2F>& p, const D2D1_COLOR_F& c) {
    ID2D1PathGeometry* g = path(p, true);
    if (!g) return;
    target_->FillGeometry(g, brush(c), NULL);
    g->Release();
}

void Painter::dot(float x, float y, float radius, const D2D1_COLOR_F& c, const D2D1_COLOR_F& ring) {
    D2D1_ELLIPSE outer = D2D1::Ellipse(D2D1::Point2F(x, y), radius + 2, radius + 2);
    target_->FillEllipse(&outer, brush(ring));
    D2D1_ELLIPSE e = D2D1::Ellipse(D2D1::Point2F(x, y), radius, radius);
    target_->FillEllipse(&e, brush(c));
}

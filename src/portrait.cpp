#include "portrait.h"

#include <d2d1helper.h>

#include <algorithm>
#include <cmath>

#include "text.h"

namespace {

D2D1_COLOR_F mix(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, double t) {
    float f = float(std::min(1.0, std::max(0.0, t)));
    return D2D1::ColorF(a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f);
}

Box centered(const Box& area, float w, float h) {
    return {std::floor(area.x + (area.w - w) / 2), std::floor(area.y + (area.h - h) / 2), w, h};
}

// Against the right edge, where the text below the band ends.
Box flushRight(const Box& area, float w, float h) {
    return {area.right() - w, std::floor(area.y + (area.h - h) / 2), w, h};
}

D2D1_POINT_2F at(float x, float y) { return D2D1::Point2F(x, y); }

// The carrier a chip is mounted on, with its contacts and the pin 1 mark.
void package(Painter& p, const Box& b) {
    const BoardColors& c = boardColors();
    p.fill(b, c.package, 5);
    p.outline(b, c.edge, 5);
    const float pitch = 10;
    int across = int((b.w - 28) / pitch), down = int((b.h - 28) / pitch);
    float x0 = b.x + (b.w - (across - 1) * pitch) / 2, y0 = b.y + (b.h - (down - 1) * pitch) / 2;
    for (int i = 0; i < across; i++) {
        float x = x0 + i * pitch - 2;
        p.fill({x, b.y + 5, 4, 3}, c.gold);
        p.fill({x, b.bottom() - 8, 4, 3}, c.gold);
    }
    for (int i = 0; i < down; i++) {
        float y = y0 + i * pitch - 2;
        p.fill({b.x + 5, y, 3, 4}, c.gold);
        p.fill({b.right() - 8, y, 3, 4}, c.gold);
    }
    p.polygon({at(b.x + 4, b.bottom() - 4), at(b.x + 13, b.bottom() - 4), at(b.x + 4, b.bottom() - 13)},
              c.gold);
}

// A run of parallel tracks from one point to another with a 45 degree bend.
void bundle(Painter& p, float x1, float y1, float x2, float y2, int lanes, float bendX) {
    const BoardColors& c = boardColors();
    const float pitch = lanes > 8 ? 2 : 3;
    for (int i = 0; i < lanes; i++) {
        float o = (i - (lanes - 1) / 2.f) * pitch;
        float a = std::floor(y1 + o) + 0.5f, b = std::floor(y2 + o) + 0.5f, rise = b - a;
        // Shifting the bend keeps the diagonal parts of the bundle parallel.
        float bend = bendX + (rise > 0 ? -o : o) * 0.4f;
        p.trace({at(x1, a), at(bend, a), at(bend + std::fabs(rise), b), at(x2, b)}, c.gold, 1);
    }
}

const char* deviceKind(int classCode) {
    switch (classCode) {
        case 0x0108: return "NVMe SSD";
        case 0x0106: return "SATA";
        case 0x0280: return "Wi-Fi";
        case 0x0200: return "Ethernet";
        case 0x0300: case 0x0302: case 0x0380: return "Graphics";
        case 0x0C03: return "USB";
        case 0x0403: return "Audio";
        default: return "Device";
    }
}

}  // namespace

const BoardColors& boardColors() {
    static const BoardColors c = {
        D2D1::ColorF(0x0D3A2B),  // mask
        D2D1::ColorF(0x15503B),  // track
        D2D1::ColorF(0x1B6A4D),  // package
        D2D1::ColorF(0x2F8A67),  // edge
        D2D1::ColorF(0x0A1713),  // die
        D2D1::ColorF(0x1D3D32),  // off
        D2D1::ColorF(0x86F2C3),  // lit
        D2D1::ColorF(0xDDB65C),  // gold
        D2D1::ColorF(0xEFF7F3),  // silk
        D2D1::ColorF(0xA9CCBD),  // silkMuted
        D2D1::ColorF(0x000F0A),  // onLit
    };
    return c;
}

void drawBoardSurface(Painter& p, const Box& band) {
    const BoardColors& c = boardColors();
    p.fill(band, c.mask);
    // Two buses that run off the right edge, behind whatever part is drawn.
    for (int i = 0; i < 7; i++) {
        float o = i * 7.f;
        p.trace({at(band.right(), band.y + 26 + o), at(band.right() - 120 - o, band.y + 26 + o),
                 at(band.right() - 120 - o - band.h, band.y + 26 + o + band.h)},
                c.track, 1.5f);
        p.trace({at(band.right(), band.bottom() - 20 - o), at(band.right() - 60 + o, band.bottom() - 20 - o),
                 at(band.right() - 60 + o - band.h, band.bottom() - 20 - o + band.h)},
                c.track, 1.5f);
    }
}

void drawProcessor(Painter& p, const Box& area, const Machine& m, const DieView& view) {
    const BoardColors& c = boardColors();
    const std::vector<Core>& cores = m.topology.cores;
    Box chip = flushRight(area, std::min(area.w, 344.f), std::min(area.h, 176.f));
    package(p, chip);
    Box die = {chip.x + 20, chip.y + 18, chip.w - 40, chip.h - 36};
    p.fill(die, c.die, 2);
    Box in = {die.x + 4, die.y + 4, die.w - 8, die.h - 8};

    if (view.showGpu) {
        Box gpu = {in.right() - in.w * 0.24f, in.y, in.w * 0.24f, in.h};
        p.fill(gpu, view.gpuLit ? c.lit : c.off, 2);
        p.text("GPU", gpu, kSilk, view.gpuLit ? c.onLit : c.silkMuted, kCenter);
        in.w -= gpu.w + 3;
    }

    // Cores on both sides of a shared cache, as on most processors that have one.
    std::string shared;
    for (const Cache& k : m.topology.caches)
        if (k.level == 3) shared = "L3 " + cacheSize(k);
    const int n = (int)cores.size();
    const int rows = n == 1 ? 1 : n <= 16 ? 2 : n <= 48 ? 4 : 6, columns = (n + rows - 1) / rows;
    const float strip = shared.empty() ? 0 : 18, gap = columns > 12 ? 2 : 3;
    const float w = (in.w - gap * (columns - 1)) / columns;
    const float h = (in.h - strip - gap * (rows - 1) - (strip ? gap : 0)) / rows;
    const int above = (rows + 1) / 2;
    for (int i = 0; i < n; i++) {
        int row = i / columns, column = i % columns;
        Box t = {in.x + column * (w + gap), in.y + row * (h + gap), w, h};
        if (row >= above && strip) t.y += strip + gap;
        double level = i < (int)view.level.size() ? view.level[i] : 0;
        p.fill(t, mix(c.off, c.lit, level), 2);
        // Where dark and light lettering have the same contrast.
        const bool bright = level > 0.38;
        const D2D1_COLOR_F ink = bright ? c.onLit : D2D1::ColorF(0xFFFFFF);
        double mhz = i < (int)view.mhz.size() ? view.mhz[i] : 0;
        if (w >= 44 && h >= 40) {
            p.text(m.coreName(i), {t.x + 6, t.y + 3, w - 12, 16}, kSilk,
                   bright ? c.onLit : c.silk);
            if (mhz > 0) p.text(format("%.0f", mhz), {t.x + 6, t.y + 18, w - 12, h - 20}, kReadout, ink);
        } else if (w >= 30 && h >= 14 && mhz > 0) {
            p.text(format("%.0f", mhz), t, kSilk, ink, kCenter);
        }
    }
    if (strip) {
        Box cache = {in.x, in.y + above * (h + gap), in.w, strip};
        p.fill(cache, c.off, 2);
        p.text(shared, cache, kSilk, c.silkMuted, kCenter);
    }
}

void drawMemoryModules(Painter& p, const Box& area, const std::vector<MemoryModule>& modules) {
    const BoardColors& c = boardColors();
    const int n = (int)std::min<size_t>(modules.size(), 8);
    if (!n) return;
    const bool small = modules[0].form == "SO-DIMM";
    const int columns = small ? std::min(n, 2) : n > 4 ? 2 : 1, rows = (n + columns - 1) / columns;
    const float gap = 12;
    float w = std::min(small ? 188.f : 360.f, (area.w - gap * (columns - 1)) / columns);
    float h = std::min(small ? 92.f : 62.f, (area.h - 24 - gap * (rows - 1)) / rows);
    Box all = flushRight(area, w * columns + gap * (columns - 1), h * rows + gap * (rows - 1));

    for (int i = 0; i < n; i++) {
        const MemoryModule& mod = modules[i];
        Box b = {all.x + (i % columns) * (w + gap), all.y + (i / columns) * (h + gap), w, h};
        if (!mod.sizeMB) {
            p.outline(b, c.edge, 3);
            p.text("Empty slot", b, kSilk, c.silkMuted, kCenter);
            continue;
        }
        p.fill(b, c.package, 3);
        p.outline(b, c.edge, 3);
        // Contacts along the lower edge, interrupted by the key notch.
        float notch = b.x + w * (small ? 0.4f : 0.54f);
        for (float x = b.x + 8; x < b.right() - 10; x += 5)
            if (std::fabs(x + 1.5f - notch) > 6) p.fill({x, b.bottom() - 8, 3, 7}, c.gold);
        p.fill({notch - 3, b.bottom() - 7, 6, 8}, c.mask);

        const int chips = small ? 4 : 8;
        const float labelWidth = small ? 0 : 92;
        float chipGap = 6, chipW = (w - 20 - labelWidth - chipGap * (chips - 1)) / chips;
        float chipTop = b.y + (small ? 30 : 9), chipH = b.bottom() - 14 - chipTop;
        for (int k = 0; k < chips; k++)
            p.fill({b.x + 10 + labelWidth + k * (chipW + chipGap), chipTop, chipW, chipH}, c.die, 1.5f);

        std::string size = bytesText(mod.sizeMB << 20);
        if (small) {
            p.text(size, {b.x + 10, b.y + 5, w - 20, 22}, kReadout, c.silk);
            p.text(mod.type, {b.x + 10, b.y + 5, w - 20, 22}, kSilk, c.silkMuted, kRight);
        } else if (h >= 46) {
            p.text(size, {b.x + 10, b.y + 6, 80, 22}, kReadout, c.silk);
            p.text(mod.type, {b.x + 10, b.y + 27, 80, 16}, kSilk, c.silkMuted);
        } else {
            p.text(size, {b.x + 10, b.y, 80, h - 6}, kSilk, c.silk);
        }
    }
}

void drawBoardMap(Painter& p, const Box& area, const Machine& m) {
    const BoardColors& c = boardColors();
    const float middle = std::floor(area.y + area.h / 2);
    Box cpu = {area.x + 132, middle - 70, 92, 140};

    // Memory slots seen from above, one track for each slot in use.
    const std::vector<MemoryModule>& slots = m.smbios.modules;
    const int n = (int)std::min<size_t>(slots.size(), 8);
    const float pitch = n > 4 ? 11 : 18, slotW = n > 4 ? 7 : 10;
    float x0 = cpu.x - 40 - n * pitch;
    int used = 0;
    for (int i = 0; i < n; i++) used += slots[i].sizeMB != 0;
    for (int i = 0, k = 0; i < n; i++) {
        Box slot = {x0 + i * pitch, middle - 58, slotW, 116};
        if (slots[i].sizeMB) {
            float y = std::floor(middle + (k++ - (used - 1) / 2.f) * 9) + 0.5f;
            p.hairline(slot.right(), y, cpu.x, y, c.gold);
        }
    }
    for (int i = 0; i < n; i++) {
        Box slot = {x0 + i * pitch, middle - 58, slotW, 116};
        p.fill(slot, slots[i].sizeMB ? c.lit : c.mask, 2);
        p.outline(slot, slots[i].sizeMB ? c.lit : c.edge, 2);
    }
    if (n) p.text("RAM", {x0 - 10, middle + 62, n * pitch + 16, 18}, kSilk, c.silkMuted, kCenter);

    std::vector<const PciDevice*> devices = m.linkedDevices();
    const int shown = (int)std::min<size_t>(devices.size(), 4);
    const float boxH = 38, gap = 8, total = shown * boxH + (shown - 1) * gap;
    Box first = {area.right() - 124, middle - total / 2, 124, boxH};
    for (int i = 0; i < shown; i++) {
        const PciDevice& d = *devices[i];
        Box b = first;
        b.y += i * (boxH + gap);
        // The tracks leave the package closer together than the boxes are, so
        // every bundle has a short bend and none of them cross.
        float from = middle + (b.y + boxH / 2 - middle) * 0.72f;
        bundle(p, cpu.right(), from, b.x, b.y + boxH / 2, std::min(d.linkWidth, 16), cpu.right() + 12);
        p.fill(b, c.package, 4);
        p.outline(b, c.edge, 4);
        p.text(deviceKind(d.classCode), {b.x + 10, b.y + 3, b.w - 16, 18}, kSilk, c.silk);
        p.text(linkText(d.linkGen, d.linkWidth), {b.x + 10, b.y + 18, b.w - 16, 16}, kSilk, c.silkMuted);
    }

    package(p, cpu);
    Box die = {cpu.x + 15, cpu.y + 16, cpu.w - 30, 66};
    p.fill(die, c.die, 2);
    p.text("CPU", die, kSilk, c.silk, kCenter);
    Box hub = {cpu.x + 15, cpu.y + 88, cpu.w - 30, 36};
    p.fill(hub, c.die, 2);
    p.text("Chipset", hub, kSilk, c.silkMuted, kCenter);
}

void drawGraphicsChip(Painter& p, const Box& area, const Gpu& gpu) {
    const BoardColors& c = boardColors();
    Box card = flushRight(area, std::min(area.w, 330.f), std::min(area.h, 176.f));
    p.fill(card, c.package, 5);
    p.outline(card, c.edge, 5);
    for (float x = card.x + 60; x < card.x + 230; x += 6) p.fill({x, card.bottom() - 9, 4, 8}, c.gold);

    Box chip = centered({card.x, card.y, card.w, card.h - 10}, 116, 116);
    p.fill(chip, c.mask, 3);
    p.outline(chip, c.gold, 3);
    Box die = {chip.x + 14, chip.y + 14, chip.w - 28, chip.h - 28};
    p.fill(die, c.lit, 2);
    p.text("GPU", {die.x, die.y + 18, die.w, 24}, kReadout, c.onLit, kCenter);
    p.text(format("%04X", gpu.device), {die.x, die.y + 42, die.w, 18}, kSilk, c.onLit, kCenter);
    for (int side = 0; side < 2; side++) {
        for (int i = 0; i < 4; i++) {
            float x = side ? chip.right() + 14 : chip.x - 14 - 40;
            Box v = {x, chip.y + 2 + i * 29.f, 40, 24};
            p.fill(v, c.die, 1.5f);
        }
    }
}

// Flash chips with a grid of cells each, filled from the left.
static void drawFlash(Painter& p, const Box& area, int columns, int rows, double used) {
    const BoardColors& c = boardColors();
    const int across = 6, down = 7, total = columns * rows * across * down;
    const int lit = used > 0 ? std::max(1, int(used * total + 0.5)) : 0;
    const float gap = 8, w = (area.w - gap * (columns - 1)) / columns, h = (area.h - gap * (rows - 1)) / rows;
    for (int chip = 0; chip < columns * rows; chip++) {
        Box b = {area.x + (chip % columns) * (w + gap), area.y + (chip / columns) * (h + gap), w, h};
        p.fill(b, c.die, 2);
        const float cw = (w - 8 + 2) / across, ch = (h - 8 + 2) / down;
        for (int i = 0; i < across * down; i++) {
            // Column by column, so a half full drive looks like a level.
            Box cell = {b.x + 4 + (i / down) * cw, b.y + 4 + (down - 1 - i % down) * ch, cw - 2, ch - 2};
            p.fill(cell, chip * across * down + i < lit ? c.lit : c.off);
        }
    }
}

void drawDrive(Painter& p, const Box& area, const Drive& drive) {
    const BoardColors& c = boardColors();
    const double used = drive.usedFraction();
    const std::string label = drive.volumes.empty() ? "No volumes" : format("%.0f%% full", used * 100);

    if (drive.ssd && (drive.bus == "NVMe" || drive.bus == "RAID")) {  // an M.2 stick
        Box b = flushRight(area, std::min(area.w, 344.f), 88);
        b.y -= 8;
        p.fill(b, c.package, 4);
        p.outline(b, c.edge, 4);
        for (float y = b.y + 9; y < b.bottom() - 10; y += 5)
            if (std::fabs(y + 1.5f - (b.bottom() - 25)) > 5) p.fill({b.x + 1, y, 8, 3}, c.gold);
        p.fill({b.x - 1, b.bottom() - 28, 11, 6}, c.mask);
        p.clip({b.x, b.y, b.w + 1, b.h});
        p.dot(b.right() + 1, b.y + b.h / 2, 9, c.mask, c.gold);  // half a screw hole
        p.unclip();
        Box controller = {b.x + 20, b.y + 18, 52, 52};
        p.fill(controller, c.die, 2);
        p.text(drive.bus, controller, kSilk, c.silk, kCenter);
        drawFlash(p, {b.x + 84, b.y + 14, b.w - 84 - 20, 60}, 4, 1, used);
        p.text(label, {b.x, b.bottom() + 6, b.w, 18}, kSilk, c.silkMuted, kRight);
        return;
    }
    if (!drive.hardDisk) {
        Box b = flushRight(area, 232, 148);
        b.y -= 8;
        p.fill(b, c.package, 5);
        p.outline(b, c.edge, 5);
        for (float y = b.y + 34; y < b.bottom() - 36; y += 6) p.fill({b.x + 1, y, 7, 4}, c.gold);
        drawFlash(p, {b.x + 24, b.y + 14, b.w - 38, b.h - 28}, 3, 2, used);
        p.text(label, {b.x, b.bottom() + 6, b.w, 18}, kSilk, c.silkMuted, kRight);
        return;
    }
    // A hard disk fills from the outer edge inwards.
    Box b = flushRight(area, 244, 160);
    b.y -= 8;
    p.fill(b, c.package, 5);
    p.outline(b, c.edge, 5);
    const float x = b.x + 88, y = b.y + 80, outer = 70, inner = 22;
    const float reached = std::sqrt(outer * outer - float(used) * (outer * outer - inner * inner));
    p.dot(x, y, outer, used > 0 ? c.lit : c.off, c.die);
    if (used > 0) p.dot(x, y, reached, c.off, c.off);
    p.dot(x, y, inner, c.package, c.die);
    p.dot(x, y, 5, c.gold, c.gold);
    const float px = b.right() - 34, py = b.bottom() - 32;
    p.polygon({at(px - 9, py - 7), at(px + 7, py + 9), at(x + 34, y + 12)}, c.silkMuted);
    p.dot(px, py, 11, c.die, c.gold);
    p.text(label, {b.x, b.bottom() + 6, b.w, 18}, kSilk, c.silkMuted, kRight);
}

void drawBattery(Painter& p, const Box& area, const Battery& battery, const BatteryLive& live) {
    const BoardColors& c = boardColors();
    Box b = flushRight(area, std::min(area.w, 344.f), 104);
    b.y -= 10;
    for (int i = 0; i < 4; i++) p.fill({b.right() - 8, b.y + 26 + i * 14.f, 8, 8}, c.gold);
    b.w -= 8;
    p.fill(b, c.package, 5);
    p.outline(b, c.edge, 5);
    Box in = {b.x + 12, b.y + 12, b.w - 24, b.h - 24};
    p.fill(in, c.die, 2);

    const int cells = 20;
    const double health = battery.health() > 0 ? battery.health() : 1;
    const int kept = std::max(1, int(health * cells + 0.5));
    const float gap = 3, w = (in.w - 8 + gap) / cells;
    for (int i = 0; i < cells; i++) {
        Box cell = {in.x + 4 + i * w, in.y + 4, w - gap, in.h - 8};
        if (i < kept)
            p.fill(cell, mix(c.off, c.lit, live.charge * kept - i), 1.5f);
        else
            p.outline({cell.x + 0.5f, cell.y + 0.5f, cell.w - 1, cell.h - 1}, c.off, 1.5f);
    }
    if (battery.health() <= 0) return;
    Box label = {b.x, b.bottom() + 6, b.w, 18};
    p.text(format("Holds %.1f Wh", battery.fullMWh / 1000.0), label, kSilk, c.silk);
    p.text(format("Made for %.1f Wh", battery.designedMWh / 1000.0), label, kSilk, c.silkMuted, kRight);
}

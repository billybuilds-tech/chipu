// Drawings of the hardware in this machine, made from what was read: the number
// of cores, their clocks, the memory slots, the PCI Express lanes. They are
// schematic. The counts are real, the positions on the silicon are not.
#pragma once
#include <vector>

#include "machine.h"
#include "painter.h"

// Colours of the board the parts sit on. They are the same in light and dark
// mode, like a real board.
struct BoardColors {
    D2D1_COLOR_F mask, track, package, edge, die, off, lit, gold, silk, silkMuted, onLit;
};
const BoardColors& boardColors();

void drawBoardSurface(Painter& p, const Box& band);

struct DieView {
    std::vector<double> level;  // brightness of each core, 0 to 1
    std::vector<double> mhz;    // printed on the cores that have room; may be empty
    bool showGpu;               // the processor contains a graphics unit
    bool gpuLit;                // light the graphics unit instead of the cores
};
void drawProcessor(Painter& p, const Box& area, const Machine& m, const DieView& view);
void drawMemoryModules(Painter& p, const Box& area, const std::vector<MemoryModule>& modules);
void drawBoardMap(Painter& p, const Box& area, const Machine& m);
void drawGraphicsChip(Painter& p, const Box& area, const Gpu& gpu);

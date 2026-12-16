# chipu

A small Windows program that shows what is inside a computer, from the processor and its live clocks
to the health of the drives and the battery. *Chipu* is Swahili for chip.

![The Processor page of chipu on a laptop with a Core i7-8650U](docs/processor.png)

It does the everyday part of what CPU-Z does, without a kernel driver and without administrator
rights. The whole program is one `.exe` of about 880 KB with nothing to install. Core voltage and memory
timings are the exception: they need [a driver that you install yourself](#core-voltage-and-memory-timings).

## Download

Get `chipu.exe` from the [latest release](https://github.com/billybuilds-tech/chipu/releases/latest) and
run it. It is for 64-bit Windows 10 and 11, though I have only tried it on Windows 11. The file is not
signed, so SmartScreen may warn you the first time. You can also [build it yourself](#building).

## What it shows

| Page | Content |
|---|---|
| Processor | Name, code name, process, socket, CPUID signature, microcode, instruction sets, caches, temperature, power, and core voltage with the driver |
| Clocks | Speed of every core, updated each second, with a one-minute history of clock, temperature and power |
| Board | Maker, model, chipset, BIOS, Secure Boot, and the PCI Express link of each device |
| Memory | Every slot with its module: size, type, speed, maker, part number, and the timings with the driver |
| Storage | Each drive with its health, temperature, wear, data written and hours of use, and its volumes |
| Graphics | Adapter, memory, driver, and clocks and temperature when the driver reports them |
| Battery | Charge, what it holds now against what it was made to hold, cycles, power in or out |
| Benchmark | A short score for one thread and for all threads |

![The Board page, with memory, processor, SSD and Wi-Fi joined by their PCI Express lanes](docs/board.png)

The drawing at the top of each page is made from the same readings as the text below it. The processor
has one tile per core, which gets brighter as that core speeds up. The board shows every memory slot,
filled or empty, and one track per PCI Express lane for up to four devices. Those counts are real. The
positions are not, and the map does not tell whether a device hangs on the processor or the chipset.

![The Storage page, with an SSD whose cells are lit as far as it is full](docs/storage.png)

On a drive, the lit cells show how full it is. The number of chips is made up, since no drive reports
it. The battery is drawn as wide as it was when new, and the part it has lost stays an empty outline.

![The Battery page, for a battery that holds 39% of its original capacity](docs/battery.png)

Click a value to copy it. "Copy report" and "Save report" give everything as plain text. Serial numbers are left out, so the
report is safe to post when you ask for help. From a terminal:

```
chipu.exe --report report.txt
```

The number keys or Up and Down switch pages, Ctrl+C copies the report and Ctrl+S saves it. The window
follows the light or dark mode of Windows.

## Measuring a clock without a driver

![The Clocks page, with 15 seconds of full load in the history](docs/clocks.png)

Tools like this one normally load a kernel driver, because the registers that hold the clock speed
cannot be read by an ordinary program. chipu times the processor instead.

Each core runs a chain of 32-bit multiplications where every step needs the result of the step
before. The core cannot run them in parallel or skip ahead, and each one takes 3 cycles, so a chain
of 16,000 multiplications is 48,000 cycles. Dividing by the time it took gives the clock. An interrupt
can only make a run look slower, so chipu repeats the chain 12 times and keeps the fastest run.

I checked this against the Windows performance counter `% Processor Performance`, with one core under
full load on the Core i7-8650U:

| Source | Average over several seconds |
|---|---:|
| chipu | 3,924 MHz |
| Windows counter | 3,946 MHz |

The multiplier and bus speed are worked out from that clock. On this laptop an idle core measures
797.5 MHz, which is 8 x 99.69 MHz. If a reading does not fit a whole multiplier, the page says
"100 MHz (nominal)" instead of inventing a bus speed.

The code is in [src/clock.cpp](src/clock.cpp).

## Where the rest comes from

- CPUID gives the processor's name, signature and instruction sets. It has no code names, so those come
  from a table in [src/codenames.cpp](src/codenames.cpp).
- The SMBIOS tables, which the firmware leaves in memory, describe the board, BIOS and memory modules.
- Windows lists the cores, caches and PCI devices.
- DXGI lists the graphics adapters. Their clocks and temperatures come from the same gdi32 calls that
  Task Manager uses.
- The temperature and power of the processor come from two sets of Windows performance counters,
  "Thermal Zone Information" and "Energy Meter". The temperature is one value for the whole processor, and
  with PawnIO it comes from the processor itself.
- Drives answer a storage query that needs no access rights. For an NVMe drive it returns the health
  log, which has the wear, the hours and the data written.
- Batteries are asked through the Windows battery driver. On the test laptop the capacities and the
  cycle count match those in `powercfg /batteryreport`.

## Core voltage and memory timings

These two sit in registers that only a kernel driver can read. chipu does not bring one. It can use
[PawnIO](https://pawnio.eu), a signed driver made by other people, and the "More sensors" page leads
through the two steps:

1. Install PawnIO from its site, or with `winget install namazso.PawnIO`.
2. Let chipu restart as administrator, because the driver answers only to administrators.

The voltage then appears on the Processor page and the timings on the Memory page, and both go into the
report. The "More sensors" page itself disappears. On Intel the temperature also comes from the processor
then, instead of from Windows.

An idle laptop slows its memory down and changes the timings with it. So chipu keeps the memory busy for
half a second when it starts, and shows the timings at full speed next to the current ones. This is what it
read on the Core i7-8650U with two DDR4 modules that run at 2400 MT/s:

| | Idle | Under load |
|---|---:|---:|
| Memory speed | 1333 MT/s | 2400 MT/s |
| CL-tRCD-tRP-tRAS | 10-10-10-28 | 17-17-17-39 |
| Highest core voltage | 0.608 V | 1.211 V |

The firmware gives the same 2400 MT/s, and 17-17-17-39 is the standard timing for that speed.

chipu only reads. PawnIO runs small signed modules, and the three that chipu carries are listed in
[third_party/pawnio](third_party/pawnio). The Intel voltage module can also write some registers, but
chipu never calls that part.

Which register holds which timing differs between processor generations. The table in
[src/registers.cpp](src/registers.cpp) covers Intel Core from the second generation on, with gaps, and
desktop and laptop AMD Zen. For the rest the page says "Not reported". The voltage of AMD Zen 4 and later is
missing too.

## Limits

- Core voltage and memory timings have been read on one processor only, the i7-8650U. The register layouts
  of the others come from Intel's datasheets and from Memtest86+, and are tested with made-up registers. I
  have not compared the voltage with another program.
- Not every computer reports the temperature and power of its processor. Firmware names its thermal
  zones freely, and chipu only trusts one that has "CPU" in its name. Otherwise it says "Not reported".
- The temperature from Windows can get stuck. On the test laptop it first followed the load up to 98 °C.
  Later it stayed at 85 °C, idle and at full load, while the idle processor itself said 44 °C. So without
  PawnIO, chipu shows it only while it keeps changing. It starts as "Not reported", and `--report` leaves it
  at that.
- Wear and hours are read from NVMe drives only. SATA and USB drives show less.
- I have only run it on one computer, an HP EliteBook 840 G5. The tests cover other processors through
  their known CPUID signatures, not on real hardware.
- The 3-cycle figure holds for Intel Core since Nehalem, for Intel E-cores and for AMD Zen. AMD's
  Bulldozer family and the first Atoms take longer per multiplication, so their clocks read too low.
- Intel's driver for the UHD 620 reports neither clock nor temperature, and the Graphics page says so.
- The benchmark compares computers only roughly. In fifteen runs on the charger, the test laptop scored
  between 8,900 and 10,100 on one thread and between 39,000 and 55,000 on all of them. In two other
  runs the core stayed near 3.2 GHz instead of 4.2 GHz and the one-thread score fell to about 7,100
  and 7,500, so the page lists the clock next to each score.
- While it is open, chipu uses 1 to 6% of one core on that laptop, most of it for drawing. Sampling
  stops when the window is minimized.
- The window is drawn with Direct2D and does not work with screen readers. The text report does.

## Building

You need a 64-bit MinGW-w64 GCC, version 4.9 or later. The one inside Dev-C++ 5.11 works.

```
mingw32-make
mingw32-make test
```

The tests feed known and damaged data to the decoders. The SMBIOS parser also gets 20,000 corrupted
tables, each placed against a protected memory page, so reading one byte too far would crash the test.

## License

[MIT](LICENSE), except for the three PawnIO modules in [third_party/pawnio](third_party/pawnio), which are
under the LGPL 2.1. chipu is not affiliated with CPUID, the makers of CPU-Z, or with PawnIO.

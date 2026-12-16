# Builds with any 64-bit MinGW-w64 GCC from 4.9 on:  mingw32-make
CXX      = g++
WINDRES  = windres
SHELL    = cmd.exe
CXXFLAGS = -std=c++14 -O2 -Wall -Wextra -D_WIN32_WINNT=0x0601 -DUNICODE -D_UNICODE -Isrc
LDFLAGS  = -static -s
LIBS     = -ld2d1 -ldwrite -ldxgi -ldwmapi -lsetupapi -lpdh -lcomdlg32 -lgdi32 -lole32 -luuid

SOURCES  = $(wildcard src/*.cpp)
OBJECTS  = $(SOURCES:src/%.cpp=build/%.o)
TESTED   = $(filter-out $(addprefix build/,main.o window.o painter.o portrait.o monitor.o),$(OBJECTS))

all: chipu.exe

chipu.exe: $(OBJECTS) build/chipu.res.o
	$(CXX) -mwindows $(LDFLAGS) -o $@ $^ $(LIBS)

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -MMD -MP -c -o $@ $<

build/chipu.res.o: assets/chipu.rc assets/chipu.ico assets/chipu.manifest $(wildcard third_party/pawnio/*.bin) | build
	$(WINDRES) --include-dir=assets -O coff -o $@ $<

build/tests.exe: tests/tests.cpp $(TESTED) | build
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ $(LIBS)

test: build/tests.exe
	build\tests.exe

build:
	if not exist build mkdir build

clean:
	if exist build rmdir /s /q build
	if exist chipu.exe del chipu.exe

-include $(OBJECTS:.o=.d)

.PHONY: all test clean

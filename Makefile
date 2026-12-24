# Umihara Kawase: matching disassembly and PC port. README.md says what needs what.
TOOLS   := tools/bin
PY      := $(or $(abspath $(wildcard .venv/bin/python)),python3)
BASEROM := baserom/umihara.sfc
TARGET  := build/umihara.sfc
OBJS    := $(patsubst src/%.s,build/%.o,$(sort $(wildcard src/bank*.s)))

.PHONY: all check disasm info clean pc run windows package test test-long
all: check


$(TARGET): $(OBJS) cfg/snes.cfg
	$(TOOLS)/ld65 -C cfg/snes.cfg -o $@ -m build/umihara.map $(OBJS)

build/%.o: src/%.s $(wildcard src/*.inc) $(BASEROM)
	@mkdir -p build
	$(TOOLS)/ca65 -I src -g -o $@ $<

$(BASEROM):
	@echo "This needs your own ROM as $(BASEROM) (see README.md). Building the PC program does not: make pc"; false

# src/bank*.s is the original's code, made from your ROM; it is not in git
ifeq ($(wildcard src/bank00.s),)
check:
	$(MAKE) disasm
	$(MAKE) check
else
check: $(TARGET)
	@sha1sum -c baserom/umihara.sha1 --status && echo "OK: $(TARGET) matches" || \
	  { echo "MISMATCH"; cmp -l $(BASEROM) $(TARGET) | head -20; exit 1; }
endif

# The readable C as a program: pc/ is the machine under it.
# CMakeLists.txt builds the same program from the same files; keep the two in step.
PC_CC     ?= gcc
PC_CFLAGS ?= -std=gnu11 -O2 -g -Wall -Wno-unused -Wno-multichar -Wno-align-mismatch -Wno-constant-conversion -fno-strict-aliasing -fwrapv
PC_LDFLAGS ?=
PC_DEFS   := -DUMIHARA_PROGRAM
# SPC700=1: the reference build whose sound comes from the original program on an emulated sound CPU (use a PCB of its own)
SPC700    ?=
PC_DEFS   += $(if $(SPC700),-DSPC700_SOUND)
PC_INC    := -Ipc/snes -Ipc/lakesnes
PCB       ?= build/pc
PCW       ?= build/pc-win
PC_FRONT  := pc/window.c pc/menu.c pc/settings.c $(wildcard pc/ui*.c)
PC_HOST   := $(filter-out pc/headless.c $(PC_FRONT) $(if $(SPC700),pc/native_sound.c),$(wildcard pc/*.c))
PC_SHARED := $(if $(SPC700),pc/snes/apu_glue.c $(wildcard pc/lakesnes/*.c),pc/lakesnes/statehandler.c)
# other people's code: every pc/3rd/<library>/*.c is compiled, without warnings
PC_3RD    := $(wildcard pc/3rd/*/*.c)
PC_GAME   := $(filter-out $(if $(SPC700),c/spcdriver.c),$(wildcard c/*.c))
PC_HDRS   := $(wildcard c/*.h pc/*.h pc/3rd/*/*.h pc/snes/*.h pc/lakesnes/*.h)
# objects of $(call pc_objs,folder): c_*.o the game, *.o pc/, shared_*.o pc/snes and pc/lakesnes, 3rd_*.o pc/3rd
pc_objs    = $(patsubst c/%.c,$(1)/c_%.o,$(PC_GAME)) $(patsubst pc/%.c,$(1)/%.o,$(PC_HOST)) \
             $(patsubst %.c,$(1)/shared_%.o,$(notdir $(PC_SHARED))) $(patsubst %.c,$(1)/3rd_%.o,$(notdir $(PC_3RD)))
front_objs = $(patsubst pc/%.c,$(1)/%.o,$(PC_FRONT))
vpath %.c pc/snes pc/lakesnes $(sort $(dir $(PC_3RD)))

# $(call pc_rules,folder,compiler,flags,SDL flags)
define pc_rules
$(1)/c_%.o: c/%.c $(PC_HDRS)
	@mkdir -p $(1)
	$(2) $(3) $(PC_DEFS) -c -o $$@ $$<
$(call front_objs,$(1)): SDL_INC := $(4)
$(1)/%.o: pc/%.c $(PC_HDRS)
	@mkdir -p $$(@D)
	$(2) $(3) $(PC_DEFS) $(PC_INC) $$(SDL_INC) -c -o $$@ $$<
$(1)/shared_%.o: %.c $(PC_HDRS)
	@mkdir -p $(1)
	$(2) $(filter-out -W%,$(3)) -w $(PC_INC) -c -o $$@ $$<
$(1)/3rd_%.o: %.c $(PC_HDRS)
	@mkdir -p $(1)
	$(2) $(filter-out -W%,$(3)) -w -c -o $$@ $$<
endef
$(eval $(call pc_rules,$(PCB),$(PC_CC),$(PC_CFLAGS),$$(shell sdl2-config --cflags)))

$(PCB)/umihara_headless: $(call pc_objs,$(PCB)) $(PCB)/headless.o
	$(PC_CC) $(PC_LDFLAGS) -o $@ $^ -lm
$(PCB)/umihara: $(call pc_objs,$(PCB)) $(call front_objs,$(PCB))
	$(PC_CC) $(PC_LDFLAGS) -o $@ $^ $(shell sdl2-config --libs) -lm
pc: $(PCB)/umihara $(PCB)/umihara_headless
run: $(PCB)/umihara
	$(PCB)/umihara $(BASEROM)

# Windows: one exe, with MinGW-w64 and SDL2's MinGW release, unpacked in build/ or wherever MINGW_ROOT and SDL2_WIN point. umihara_headless.exe is for tests (packaging/wine_check.py)
MINGW_ROOT ?= $(firstword $(wildcard build/mingw-root/usr))
SDL2_WIN   ?= $(firstword $(wildcard build/sdl2-mingw/SDL2-*/x86_64-w64-mingw32))
WIN_CC     ?= $(MINGW_ROOT)/bin/x86_64-w64-mingw32-gcc-posix
WIN_RC     ?= $(MINGW_ROOT)/bin/x86_64-w64-mingw32-windres
WIN_CFLAGS ?= $(PC_CFLAGS)
WIN_LIBS   := $(SDL2_WIN)/lib/libSDL2.a -ldinput8 -ldxguid -ldxerr8 -luser32 -lgdi32 -lwinmm -limm32 -lole32 \
              -loleaut32 -lshell32 -lsetupapi -lcomdlg32 -lversion -luuid -lcfgmgr32
# __USE_MINGW_ANSI_STDIO: printf knows %zu, which msvcrt.dll does not
$(eval $(call pc_rules,$(PCW),$(WIN_CC),$(WIN_CFLAGS) -D__USE_MINGW_ANSI_STDIO=1,-I$(SDL2_WIN)/include -I$(SDL2_WIN)/include/SDL2))
$(PCW)/resources.o: packaging/windows/umihara.rc packaging/windows/umihara.manifest
	@mkdir -p $(PCW)
	$(WIN_RC) --preprocessor=$(MINGW_ROOT)/bin/x86_64-w64-mingw32-cpp-posix --preprocessor-arg=-xc --preprocessor-arg=-DRC_INVOKED -I packaging/windows -o $@ $<
windows: $(PCW)/umihara.exe $(PCW)/umihara_headless.exe
$(PCW)/umihara.exe: $(call pc_objs,$(PCW)) $(call front_objs,$(PCW)) $(PCW)/resources.o
	$(WIN_CC) -s -static -mwindows -o $@ $^ $(WIN_LIBS)
$(PCW)/umihara_headless.exe: $(call pc_objs,$(PCW)) $(PCW)/headless.o $(PCW)/resources.o
	$(WIN_CC) -s -static -o $@ $^

# everything that can be checked in about a minute; test-long: more of it, and the same game from other compilers and on Windows
test: pc
	$(PY) tools/check_all.py --exe $(PCB)/umihara_headless
test-long: pc
	$(PY) tools/check_all.py --exe $(PCB)/umihara_headless --long
	$(PY) packaging/compare_builds.py
# build/dist/umihara-windows.zip, umihara-linux.tar.gz
package:
	$(PY) packaging/make_packages.py
print-%:
	@echo $($*)

disasm: $(BASEROM)
	$(PY) tools/code_map.py unpack
	$(PY) tools/disasm.py

info:
	$(PY) tools/rominfo.py $(BASEROM)

clean:
	find build -mindepth 1 -maxdepth 1 ! -name cap -exec rm -rf {} +   # build/cap: captures, some made by hand (docs/GUIDE.md)

# Sopwith for the Casio Loopy
#
# Produces:
#   LoopySopwith.bin             - native big-endian (LoopyMSE, Floopy Drive)
#   LoopySopwith-byteswapped.bin - byteswapped (mask-ROM / some flashers)
#
# Layout follows the loopy-homebrew-template: boot/ is the SH-1 startup and
# vector table, src/ is the unmodified-as-possible Sopwith core, and
# platform/ is the Loopy backend that replaces the game's SDL layer.

# Cart battery-backed save RAM (used for config + high scores).
SRAMSIZE  = 8K
# The game recurses through its object lists; give it room.
STACKSIZE = 8K
ROMSIZE   = 4M

# SuperH cross-compiler, from the Wonderful Toolchain. The default is the
# standard system-wide install location; override WONDERFUL_TOOLCHAIN if you
# installed it elsewhere, e.g. into your home directory when root was not
# available:
#
#   make WONDERFUL_TOOLCHAIN=$HOME/wonderful
#
# Also required: python3 (ROM checksum fixer) and dd (byteswapped image).
WONDERFUL_TOOLCHAIN ?= /opt/wonderful
TOOLBIN ?= $(WONDERFUL_TOOLCHAIN)/toolchain/gcc-sh-elf/bin/
PREFIX  ?= sh-elf-
CC  = $(TOOLBIN)$(PREFIX)gcc
OBJ = $(TOOLBIN)$(PREFIX)objcopy

FIXROM = /usr/bin/env python3 ./tools/fixrom.py

OBJDIR = ./obj
ROM    = ./LoopySopwith.bin
ROMSWP = ./LoopySopwith-byteswapped.bin
# Kept alongside the ROMs; carries the DWARF info for debugging.
ELF    = ./LoopySopwith.elf

LDSCRIPT = ./tools/loopy.ld

SRCS_S = $(wildcard boot/*.s)
SRCS_C = $(wildcard boot/*.c) $(wildcard platform/*.c) $(wildcard src/*.c)

OBJS = $(patsubst %.s,$(OBJDIR)/%.o,$(SRCS_S)) \
       $(patsubst %.c,$(OBJDIR)/%.o,$(SRCS_C))

OPTIMIZE = -O2

INCLUDES = -Iinclude -Iplatform -Isrc

CFLAGS  = $(OPTIMIZE) -g -gdwarf-4
CFLAGS += -m1 -mrenesas
# Emit header dependencies alongside each object. Without these, editing a
# header rebuilds nothing -- changing PACKAGE_VERSION in platform/config.h
# left a stale title screen baked into swtitle.o, which is exactly the kind
# of bug that survives all the way to hardware.
CFLAGS += -MMD -MP
CFLAGS += -ffreestanding
CFLAGS += -falign-functions=4 -ffunction-sections -fdata-sections
CFLAGS += -fomit-frame-pointer -fno-asynchronous-unwind-tables -fno-unwind-tables
CFLAGS += $(INCLUDES)
# The game is built for this target only; make that visible to the sources.
CFLAGS += -DCASIO_LOOPY
# Boot checkpoint trace via a scratch VDP register; see lp_platform.h.
#
# Note: make compares file timestamps, not CFLAGS, so toggling this on its own
# rebuilds nothing. Run `make clean` when you change it.
TRACE ?= 0
ifeq ($(TRACE),1)
CFLAGS += -DLP_TRACE_BOOT
endif
# On-screen frame-time breakdown; see platform/lp_profile.c. Off by default --
# it costs a text line and a handful of clock reads per frame, and the numbers
# only mean anything on real hardware anyway.
#
# Same timestamp caveat as TRACE: run `make clean` when you change it.
PROFILE ?= 0
ifeq ($(PROFILE),1)
CFLAGS += -DLP_PROFILE
endif
# Present the frame with the CPU instead of the on-chip DMAC. The DMA path is
# the default, is several times faster, and has been run on hardware clean --
# but a burst stalls the CPU, so the DMAC is the first thing to suspect if
# sound or input ever go wrong. This is the escape hatch: build with it and see
# whether the symptom goes away.
#
# Same timestamp caveat as TRACE: run `make clean` when you change it.
LP_BLIT_CPU ?= 0
ifeq ($(LP_BLIT_CPU),1)
CFLAGS += -DLP_BLIT_CPU
endif
# Synth voice overrides for platform/lp_sound.c. The uPD937's instrument list
# is undocumented, so the defaults are guesses; the shortlists offered in the
# options menu can be replaced from here without editing the source, e.g.
#
#   make SNDDEFS='-DLPSND_TONE_VOICE=1 -DLPSND_PULSE_VOICE=3'
#
# Same caveat as TRACE: make compares timestamps and not CFLAGS, so touch
# platform/lp_sound.c (or run `make clean`) when you change this.
SNDDEFS ?=
CFLAGS  += $(SNDDEFS)
# The Sticker Shock splash at power-on (platform/lp_splash.c). SPLASH=0 leaves
# it out, for a test ROM that should get to the title at once.
SPLASH ?= 1
ifeq ($(SPLASH),0)
CFLAGS += -DLP_NO_SPLASH
endif

SIZEDEFS  = -Wl,--defsym=SRAMSIZE=$(SRAMSIZE)
SIZEDEFS += -Wl,--defsym=STACKSIZE=$(STACKSIZE)

LDFLAGS  = -nostartfiles -Wl,--gc-sections -Wl,--no-warn-rwx-segment
LDFLAGS += -Wl,--orphan-handling=error -Wl,--print-memory-usage
LDFLAGS += $(SIZEDEFS) -Wl,-T $(LDSCRIPT)

# picolibc supplies string/memory routines, snprintf and malloc. It must come
# after the objects; the stdio FILE layer is never referenced (see lp_sys.c).
LIBS = -lc

# Note: the printf family comes from platform/lp_printf.c, not picolibc --
# this toolchain's default picolibc printf silently drops %s and field widths.
# See that file for details. picolibc still supplies string/memory and malloc.

# The version: the newest v* tag in the git history, by tools/version.py,
# which rewrites the header only when the text changes. `make gen` refreshes
# it every time, in the source tree where .git is; the file rule is for a
# build that starts without one.
GEN_VERSION = platform/lp_version.h

.PHONY: all clean rom dump gen version

all: rom

version:
	python3 tools/version.py $(GEN_VERSION)

$(GEN_VERSION):
	python3 tools/version.py $@

gen: version

rom: $(ROM) $(ROMSWP)

# The header must exist before anything that includes it is compiled.
$(OBJS): $(GEN_VERSION)

$(ELF): $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@

$(ROM): $(ELF)
	$(OBJ) -O binary $< $@
	$(FIXROM) $@

# Byteswapped variant for tooling that expects 16-bit word-swapped images.
$(ROMSWP): $(ROM)
	dd if=$< of=$@ conv=swab status=none

$(OBJDIR)/%.o: %.s
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

dump:
	@echo "size: $$(stat -c%s $(ROM)) bytes"
	@od -Ax -tx1 $(ROM) | head -2

clean:
	rm -rf $(OBJDIR) $(ELF) $(ROM) $(ROMSWP)

# Pull in the generated header dependencies. Must come last, and the dash
# suppresses the "no such file" noise on a clean tree.
-include $(OBJS:.o=.d)

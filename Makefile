# GameCube-benchmark. Bouwen met ./build.sh (eerst data/ vullen met tools/romprep.py).
ifeq ($(strip $(DEVKITPPC)),)
$(error "DEVKITPPC not set; use ./build.sh")
endif
# release met libogc2; TEST=1 met gewone libogc voor Dolphin (zie lemmings-gc)
ifdef TEST
include $(DEVKITPPC)/gamecube_rules
PACKDIR ?= pack32x
PACKSUF := $(if $(PACK),-pack$(if $(filter-out pack32x,$(PACKDIR)),-$(PACKDIR)))
TARGET := vrbench-test$(PACKSUF)
BUILD  := build/gc-test$(PACKSUF)
# PACK=1: de set met extra banen inbakken in plaats van het origineel
DATADIR := data$(if $(PACK),/$(PACKDIR))
EMBED  := 1
LIBS   := -logc -lm
else
include $(DEVKITPRO)/libogc2/gamecube_rules
TARGET := vrbench
BUILD  := build/gc
LIBS   := -lfat -logc -lz -lm -L$(DEVKITPRO)/portlibs/ppc/lib
ZINC   := -I$(DEVKITPRO)/portlibs/ppc/include
endif
BENCH_FRAMES ?= 3600
# 1 = munt, start en vol gas (core/autoplay.h); 0 = attract-modus
BENCH_RACE ?= 1

OBJS := $(addprefix $(BUILD)/,core/v60.o core/tgp.o core/tgp_jit.o core/machine.o core/geo.o $(if $(EMBED),,core/romset.o) gc/main.o gc/video.o gc/audio.o gc/menu.o core/sound/board.o core/sound/multipcm.o $(addprefix core/sound/,ymfm/ymfm_opn.o ymfm/ymfm_adpcm.o ymfm/ymfm_ssg.o m68k/m68kcpu.o m68k/m68kops.o m68k/softfloat/softfloat.o) $(if $(EMBED),,gc/dolfile.o) $(if $(EMBED),gc/data.o))
# x86 heeft een signed char en fuseert geen vermenigvuldig-optel; PowerPC standaard wel
FLAGS := -MMD -MP -g -O3 -Wall -Wno-unused-variable -Wno-unused-but-set-variable -fsigned-char \
         -ffp-contract=off -fno-strict-aliasing $(MACHDEP) -Icore -Icore/mame/v60 -I$(LIBOGC_INC) $(ZINC) -DBENCH_FRAMES=$(BENCH_FRAMES) -DBENCH_RACE=$(BENCH_RACE) $(if $(EMBED),-DEMBED_ROMS) $(if $(DIAG),-DDIAG) $(if $(PACK),-DPACK) $(if $(NOJIT),-DNO_JIT) $(if $(JITCHECK),-DJIT_VERIFY) $(if $(WHEEL),-DBENCH_WHEEL=$(WHEEL))
# Profielgestuurd bouwen (tools/pgo.sh): PGO=gen schrijft na een autotest pgo.bin op de SD,
# PGO=use bouwt met dat profiel (data/pgo, uit een run van de eigen ROM: niet in git).
PGOFLAGS := -fprofile-info-section=gcovinfo -fno-profile-values
ifdef LTO
FLAGS += -flto
LDFLTO := -flto $(FLAGS)
endif
ifeq ($(PGO),gen)
FLAGS += -fprofile-generate=$(CURDIR)/data/pgo $(PGOFLAGS) -DPGO_GEN
LIBS  += -lgcov
endif
ifeq ($(PGO),use)
FLAGS += -fprofile-use=$(CURDIR)/data/pgo -fprofile-partial-training -fno-profile-values -Wno-missing-profile -Wno-coverage-mismatch
endif

all: $(TARGET).dol
$(BUILD)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(FLAGS) -std=gnu++17 -c $< -o $@
$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) -MMD -MP -g -O2 -Wall -fsigned-char $(MACHDEP) -I$(LIBOGC_INC) -c $< -o $@
# alleen weergave: hier mogen vermenigvuldig-optel-instructies wel (sneller), de emulatie blijft exact
$(BUILD)/core/geo.o: FLAGS += -ffp-contract=fast -fno-math-errno
$(BUILD)/gc/data.o: gc/data.S $(wildcard $(DATADIR)/*.bin)
	@mkdir -p $(dir $@)
	$(CC) $(MACHDEP) $(if $(PACK),-DPACK) -Wa,-I,$(DATADIR) -c $< -o $@
$(TARGET).elf: $(OBJS)
	$(CXX) $(OBJS) $(LDFLTO) -g $(MACHDEP) -Wl,-Map,$(TARGET).map -Wl,--wrap=abort,--wrap=exit -L$(LIBOGC_LIB) $(LIBS) -o $@
-include $(OBJS:.o=.d)
clean:
	rm -rf build *.elf *.dol *.map

CXXFLAGS ?= -O2 -g -std=gnu++17 -ffp-contract=off -I../core/mame/v60 -Wall -Wno-unused-variable -Wno-unused-but-set-variable
SRC = ../core/v60.cpp ../core/tgp.cpp ../core/machine.cpp ../core/geo.cpp main.cpp
vrhost: $(SRC) $(wildcard ../core/*.h ../core/mame/*) raster.h
	$(CXX) $(CXXFLAGS) -o $@ $(SRC)

# geluidsbord los op de pc: 68000 (Musashi), MultiPCM, YM3438 (ymfm)
SND = ../core/sound
M68K = $(SND)/m68k/m68kcpu.c $(SND)/m68k/m68kops.c $(SND)/m68k/softfloat/softfloat.c
sndtool: sndtool.cpp $(SND)/board.cpp $(SND)/board.h $(SND)/multipcm.cpp $(SND)/multipcm.h $(M68K) $(wildcard $(SND)/ymfm/*)
	mkdir -p obj && for f in $(M68K); do $(CC) -O2 -c $$f -o obj/$$(basename $$f .c).o || exit 1; done
	$(CXX) -O2 -g -std=gnu++17 -Wall -o $@ sndtool.cpp $(SND)/board.cpp $(SND)/multipcm.cpp $(SND)/ymfm/ymfm_opn.cpp $(SND)/ymfm/ymfm_adpcm.cpp $(SND)/ymfm/ymfm_ssg.cpp obj/m68kcpu.o obj/m68kops.o obj/softfloat.o -lm

romsettool: romsettool.cpp ../core/romset.cpp ../core/romset.h
	$(CXX) -O2 -g -std=gnu++17 -Wall -o $@ romsettool.cpp ../core/romset.cpp -lz

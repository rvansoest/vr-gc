include $(DEVKITPRO)/libogc2/gamecube_rules
FLAGS := -O2 -Wall $(MACHDEP) -I$(LIBOGC_INC)
all:
	$(CC) $(FLAGS) -c main.c -o main.o
	$(CC) $(FLAGS) -c dolfile.c -o dolfile.o
	$(CC) main.o dolfile.o $(MACHDEP) -L$(LIBOGC_LIB) -lfat -logc -o loader.elf
	$(DEVKITPPC)/bin/elf2dol loader.elf loader.dol 2>/dev/null || elf2dol loader.elf loader.dol

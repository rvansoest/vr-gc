// De omzetting van core/romset.cpp op de pc, om te vergelijken met tools/romprep.py.
// Gebruik: ./romsettool ROMMAP UITMAP [--extended]
#include "../core/romset.h"
#include <cstdio>
#include <cstring>

int main(int argc, char **argv)
{
	if (argc < 3) return fprintf(stderr, "usage: romsettool ROMDIR OUTDIR [--extended]\n"), 2;
	const bool extended = argc > 3 && !strcmp(argv[3], "--extended");
	const std::string err = romset_build(argv[1], argv[2], extended, nullptr);
	if (!err.empty()) return fprintf(stderr, "%s\n", err.c_str()), 1;
	printf("ok, present: %d\n", romset_present(argv[2], extended));
	return 0;
}

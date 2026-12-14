// Geluidsbord op de pc: sndtool DATAMAP opdrachten.txt seconden uit.wav
// opdrachten.txt: regels "videoframe byte(hex)", zoals vrhost --sound ze schrijft.
#include "../core/sound/board.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static std::vector<uint8_t> load(const std::string &p)
{
	FILE *f = fopen(p.c_str(), "rb");
	if (!f) { fprintf(stderr, "niet gevonden: %s\n", p.c_str()); exit(1); }
	std::vector<uint8_t> v;
	for (int c; (c = fgetc(f)) != EOF;) v.push_back(c);
	fclose(f);
	return v;
}

int main(int argc, char **argv)
{
	if (argc != 5) { fprintf(stderr, "gebruik: %s DATAMAP opdrachten.txt seconden uit.wav\n", argv[0]); return 1; }
	if (const char *g = getenv("GAIN")) sscanf(g, "%d %d %d", &snd::gain_pcm1, &snd::gain_pcm2, &snd::gain_ym);   // per chip, 256 = kast
	const std::string d = std::string(argv[1]) + "/";
	static auto rom = load(d + "snd.bin"), p1 = load(d + "pcm1.bin"), p2 = load(d + "pcm2.bin");
	snd::init(rom.data(), rom.size(), p1.data(), p1.size(), p2.data(), p2.size());
	std::vector<std::pair<uint32_t, uint8_t>> cmds;
	if (FILE *f = fopen(argv[2], "r")) {
		unsigned frame, byte;
		while (fscanf(f, "%u %x", &frame, &byte) == 2) cmds.push_back({frame, byte});
		fclose(f);
	}
	const int total = atoi(argv[3]) * snd::RATE;
	std::vector<int16_t> out(total * 2);
	size_t next = 0;
	const auto t0 = std::chrono::steady_clock::now();
	for (int done = 0; done < total;) {
		const double frame = (double)done / snd::RATE * 57.524;
		while (next < cmds.size() && cmds[next].first <= frame) snd::command(cmds[next++].second);
		const int n = total - done < 256 ? total - done : 256;
		snd::render(out.data() + 2 * done, n);
		done += n;
	}
	const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	FILE *w = fopen(argv[4], "wb");
	auto u32le = [w](uint32_t v) { for (int i = 0; i < 4; i++) fputc(v >> (8 * i), w); };
	auto u16le = [w](unsigned v) { fputc(v, w); fputc(v >> 8, w); };
	fputs("RIFF", w); u32le(36 + out.size() * 2); fputs("WAVEfmt ", w); u32le(16); u16le(1); u16le(2);
	u32le(snd::RATE); u32le(snd::RATE * 4); u16le(4); u16le(16); fputs("data", w); u32le(out.size() * 2);
	for (int16_t v : out) u16le((uint16_t)v);
	fclose(w);
	printf("%d s geluid in %.2f s, %zu van %zu opdrachtbytes gestuurd\n", atoi(argv[3]), s, next, cmds.size());
}

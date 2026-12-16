// Zie romset.h. Alles gaat per 64 KB, dus er is weinig geheugen nodig. Elk bestand wordt als .tmp
// geschreven en pas compleet hernoemd: na een onderbroken omzetting begint hij gewoon opnieuw.
#include "romset.h"
#include <dirent.h>
#include <sys/stat.h>
#include <zlib.h>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace {

enum { CHUNK = 64 << 10 };

struct Rom { uint32_t crc; uint32_t size; const char *name; };
enum { PROG0, PROG1, BOOT0, BOOT1, BANK0, TGPPROG = BANK0 + 8, TGPTAB0, TGPTAB1, TGPDATA0, EEPROM = TGPDATA0 + 4, SND, PCM1, PCM2, POLY0, ROMS = POLY0 + 8 };
const Rom roms[ROMS] = {
	{0x547d75ad, 0x80000, "epr-14882.14"}, {0x6bfad8b1, 0x80000, "epr-14883.15"},
	{0x6d69e695, 0x20000, "epr-14878a.4"}, {0xd45af9dd, 0x20000, "epr-14879a.5"},
	{0xadc7c208, 0x80000, "mpr-14880.6"}, {0xe5ab89df, 0x80000, "mpr-14881.7"},
	{0x6cf9c026, 0x80000, "mpr-14884.8"}, {0xf65c9262, 0x80000, "mpr-14885.9"},
	{0x92868734, 0x80000, "mpr-14886.10"}, {0x10c7c636, 0x80000, "mpr-14887.11"},
	{0x04bfdc5b, 0x80000, "mpr-14888.12"}, {0xc49f0486, 0x80000, "mpr-14889.13"},
	{0x3335a19b, 0x2000, "315-5573.bin"},
	{0x446a1085, 0x20000, "opr14742.bin"}, {0xe8953554, 0x20000, "opr14743.bin"},
	{0x61da2bb6, 0x80000, "mpr-14898.39"}, {0x2cd58bee, 0x80000, "mpr-14899.40"},
	{0xaa7c017d, 0x80000, "mpr-14900.41"}, {0x175b7a9a, 0x80000, "mpr-14901.42"},
	{0x65aac303, 0x80, "93c45.bin"},
	{0x919d9b75, 0x20000, "epr-14870a.7"}, {0xb1965190, 0x200000, "mpr-14873.32"}, {0xba6b2327, 0x200000, "mpr-14876.4"},
	{0xdcbe006b, 0x200000, "mpr-14890.26"}, {0x25832b38, 0x200000, "mpr-14891.27"},
	{0x5136f3ba, 0x200000, "mpr-14892.28"}, {0x1c531ada, 0x200000, "mpr-14893.29"},
	{0x830a71bc, 0x200000, "mpr-14894.30"}, {0xaf027ac5, 0x200000, "mpr-14895.31"},
	{0x382091dc, 0x200000, "mpr-14896.32"}, {0x74873195, 0x200000, "mpr-14897.33"},
};

// Een uitvoerbestand: delen achter elkaar; elk deel is n ROM's om en om per 'width' bytes.
struct Part { int first, n, width; };
struct Output {
	const char *name;
	int nparts; Part part[4];
	bool swap16;
	const char *extra; uint32_t extra_size;   // aanvulling uit vr-complete (tot deze maat met 0xFF)
};
const Output outputs[] = {
	{"prog.bin", 1, {{PROG0, 2, 1}}, false, nullptr, 0},
	{"boot.bin", 2, {{BOOT0, 1, 1}, {BOOT1, 1, 1}}, false, nullptr, 0},
	{"bank.bin", 4, {{BANK0, 2, 1}, {BANK0 + 2, 2, 1}, {BANK0 + 4, 2, 1}, {BANK0 + 6, 2, 1}}, false, "vrx-data.bin", 0x400000},
	{"tgpprog.bin", 1, {{TGPPROG, 1, 1}}, false, nullptr, 0},
	{"tgptab.bin", 1, {{TGPTAB0, 2, 2}}, false, nullptr, 0},
	{"tgpdata.bin", 1, {{TGPDATA0, 4, 1}}, false, "vrx-tgp.bin", 0x200000},
	{"eeprom.bin", 1, {{EEPROM, 1, 1}}, false, nullptr, 0},
	{"snd.bin", 1, {{SND, 1, 1}}, true, nullptr, 0},
	{"pcm1.bin", 1, {{PCM1, 1, 1}}, false, nullptr, 0},
	{"pcm2.bin", 1, {{PCM2, 1, 1}}, false, nullptr, 0},
	{"poly.bin", 4, {{POLY0, 2, 2}, {POLY0 + 2, 2, 2}, {POLY0 + 4, 2, 2}, {POLY0 + 6, 2, 2}}, false, "vrx-polygons.bin", 0x1000000},
};

uint32_t base_size(const Output &o)
{
	uint32_t n = 0;
	for (int p = 0; p < o.nparts; p++)
		for (int i = 0; i < o.part[p].n; i++) n += roms[o.part[p].first + i].size;
	return n;
}

struct Entry { std::string zip, name; uint32_t offset, csize, size, crc; uint16_t method; };

uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

bool is_zip(const char *name)
{
	const size_t n = strlen(name);
	return n > 4 && name[n - 4] == '.' && tolower(name[n - 3]) == 'z' && tolower(name[n - 2]) == 'i' && tolower(name[n - 1]) == 'p';
}

// Inhoudsopgave achter in de zip lezen (de maten in de koppen per bestand zijn niet betrouwbaar).
bool read_index(const std::string &zip, std::vector<Entry> &out)
{
	FILE *f = fopen(zip.c_str(), "rb");
	if (!f) return false;
	fseek(f, 0, SEEK_END);
	const long len = ftell(f);
	const long tail = len < 66000 ? len : 66000;
	std::vector<uint8_t> buf(tail > 0 ? tail : 0);
	bool ok = false;
	if (tail >= 22 && !fseek(f, len - tail, SEEK_SET) && fread(buf.data(), 1, tail, f) == (size_t)tail) {
		long e = tail - 22;
		while (e >= 0 && le32(&buf[e]) != 0x06054b50) e--;
		if (e >= 0) {
			const uint32_t count = le16(&buf[e + 10]), size = le32(&buf[e + 12]), at = le32(&buf[e + 16]);
			std::vector<uint8_t> dir(size <= 0x100000 ? size : 0);
			if (!dir.empty() && !fseek(f, at, SEEK_SET) && fread(dir.data(), 1, size, f) == size) {
				size_t p = 0;
				for (uint32_t i = 0; i < count && p + 46 <= size && le32(&dir[p]) == 0x02014b50; i++) {
					const uint32_t nl = le16(&dir[p + 28]), xl = le16(&dir[p + 30]), cl = le16(&dir[p + 32]);
					if (p + 46 + nl > size) break;
					std::string name((const char *)&dir[p + 46], nl);
					const size_t slash = name.rfind('/');
					if (slash != std::string::npos) name.erase(0, slash + 1);
					out.push_back({zip, name, le32(&dir[p + 42]), le32(&dir[p + 20]), le32(&dir[p + 24]), le32(&dir[p + 16]),
						(uint16_t)le16(&dir[p + 10])});
					p += 46 + nl + xl + cl;
				}
				ok = true;
			}
		}
	}
	fclose(f);
	return ok;
}

std::vector<std::string> zips_in(const char *dir)
{
	std::vector<std::string> v;
	if (DIR *d = opendir(dir)) {
		while (dirent *e = readdir(d))
			if (e->d_name[0] != '.' && is_zip(e->d_name)) v.push_back(std::string(dir) + "/" + e->d_name);
		closedir(d);
	}
	return v;
}

// Een bestand uit een zip, stuk voor stuk uitgepakt.
struct Stream {
	const Entry *e = nullptr;
	FILE *f = nullptr;
	z_stream z = {};
	bool inflating = false;
	uint32_t left = 0, produced = 0, crc = 0;
	std::vector<uint8_t> in;

	~Stream() { close(); }
	void close()
	{
		if (inflating) inflateEnd(&z);
		if (f) fclose(f);
		inflating = false;
		f = nullptr;
	}
	bool open(const Entry &entry)
	{
		close();
		e = &entry; left = e->csize; produced = 0; crc = crc32(0, nullptr, 0);
		in.resize(CHUNK);
		uint8_t head[30];
		f = fopen(e->zip.c_str(), "rb");
		if (!f || fseek(f, e->offset, SEEK_SET) || fread(head, 1, 30, f) != 30 || le32(head) != 0x04034b50) return false;
		if (fseek(f, le16(head + 26) + le16(head + 28), SEEK_CUR)) return false;
		if (e->method == 8) {
			z = z_stream();
			if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return false;
			inflating = true;
		}
		return e->method == 0 || e->method == 8;
	}
	// precies n bytes
	bool read(uint8_t *out, uint32_t n)
	{
		if (produced + n > e->size) return false;
		if (!inflating) {
			if (fread(out, 1, n, f) != n) return false;
		} else {
			z.next_out = out;
			z.avail_out = n;
			while (z.avail_out) {
				if (!z.avail_in && left) {
					const uint32_t get = left < CHUNK ? left : CHUNK;
					if (fread(in.data(), 1, get, f) != get) return false;
					left -= get;
					z.next_in = in.data();
					z.avail_in = get;
				}
				const int r = inflate(&z, Z_NO_FLUSH);
				if (r == Z_STREAM_END && !z.avail_out) break;
				if (r != Z_OK) return false;
			}
		}
		crc = crc32(crc, out, n);
		produced += n;
		return produced < e->size || crc == e->crc;
	}
};

struct Writer {
	FILE *f = nullptr;
	std::string tmp, path;
	std::vector<uint8_t> buf;
	uint32_t done = 0;
	~Writer() { if (f) { fclose(f); remove(tmp.c_str()); } }
	bool open(const std::string &p)
	{
		path = p; tmp = p + ".tmp";
		buf.reserve(CHUNK * 4);
		f = fopen(tmp.c_str(), "wb");
		return f != nullptr;
	}
	bool write(const uint8_t *data, uint32_t n) { done += n; return fwrite(data, 1, n, f) == n; }
	bool finish()
	{
		const bool ok = fclose(f) == 0;
		f = nullptr;
		remove(path.c_str());
		return ok && rename(tmp.c_str(), path.c_str()) == 0;
	}
};

const Entry *by_name(const std::vector<Entry> &all, const char *name)
{
	for (const Entry &e : all) if (e.name == name) return &e;
	return nullptr;
}
const Entry *by_crc(const std::vector<Entry> &all, uint32_t crc)
{
	for (const Entry &e : all) if (e.crc == crc) return &e;
	return nullptr;
}

}   // namespace

bool romset_present(const char *dir, bool extended)
{
	struct stat st;
	for (const Output &o : outputs)
		if (stat((std::string(dir) + "/" + o.name).c_str(), &st) != 0 || (uint32_t)st.st_size < base_size(o)) return false;
	return !extended || stat((std::string(dir) + "/progx.bin").c_str(), &st) == 0;
}

bool romset_has_zips(const char *romdir) { return !zips_in(romdir).empty(); }

std::string romset_build(const char *romdir, const char *outdir, bool extended, RomProgress progress)
{
	std::vector<Entry> all;
	for (const std::string &zip : zips_in(romdir))
		if (!read_index(zip, all)) return "Damaged zip file: " + zip;
	if (all.empty()) return std::string("No zip files in ") + romdir;

	// eerst kijken of alles er is, dan pas schrijven. De set van vr-complete is gepatcht: op naam zoeken.
	const Entry *found[ROMS];
	std::string missing;
	int nmissing = 0;
	for (int i = 0; i < ROMS; i++) {
		found[i] = extended ? by_name(all, roms[i].name) : by_crc(all, roms[i].crc);
		if (found[i] && found[i]->size == roms[i].size) continue;
		if (++nmissing <= 8) missing += std::string("\n  ") + roms[i].name;
	}
	if (nmissing) {
		char n[64];
		snprintf(n, sizeof n, "%d ROM file(s) missing:", nmissing);
		return n + missing + (nmissing > 8 ? "\n  ..." : "") + "\nUse the \"vr\" set from MAME (vr.zip, plus vformula.zip if split).";
	}
	const Entry *progx = extended ? by_name(all, "vrx-program.bin") : nullptr;
	if (extended && !progx) {   // Saturn-set: zelfde namen, gepatchte inhoud; een gewone MAME-set weigeren
		bool patched = false;
		for (int i = 0; i < ROMS; i++) patched |= found[i]->crc != roms[i].crc;
		if (!patched) return "This is the plain MAME set, not a set built by vrtools.";
	}

	uint32_t total = 0, done = 0;
	for (const Output &o : outputs) total += base_size(o) + (extended && o.extra && by_name(all, o.extra) ? o.extra_size : 0);
	if (progx) total += 0x100000;
	mkdir(outdir, 0777);

	std::vector<uint8_t> part(CHUNK), mix(CHUNK * 4);
	const auto fail = [](const std::string &what) { return "Cannot convert " + what + " (damaged zip or card full?)"; };
	const auto step = [&](const char *name, uint32_t n) { done += n; if (progress) progress(name, done >> 10, total >> 10); };
	// een aanvulling van vr-complete: uitpakken en tot 'size' aanvullen met 0xFF
	const auto append = [&](Writer &w, const char *name, const Entry &e, uint32_t size) {
		Stream s;
		if (!s.open(e) || e.size > size) return false;
		for (uint32_t at = 0; at < size; at += CHUNK) {
			const uint32_t n = size - at < CHUNK ? size - at : CHUNK;
			const uint32_t have = at < e.size ? (e.size - at < n ? e.size - at : n) : 0;
			if (have && !s.read(part.data(), have)) return false;
			memset(part.data() + have, 0xff, n - have);
			if (!w.write(part.data(), n)) return false;
			step(name, n);
		}
		return true;
	};

	if (!extended) remove((std::string(outdir) + "/progx.bin").c_str());
	for (const Output &o : outputs) {
		Writer w;
		if (!w.open(std::string(outdir) + "/" + o.name)) return fail(o.name);
		for (int p = 0; p < o.nparts; p++) {
			const Part &pt = o.part[p];
			std::unique_ptr<Stream[]> s(new Stream[pt.n]);
			for (int i = 0; i < pt.n; i++)
				if (!s[i].open(*found[pt.first + i])) return fail(roms[pt.first + i].name);
			const uint32_t size = roms[pt.first].size;
			const uint32_t step_in = size < (uint32_t)CHUNK / 4 ? size : CHUNK / 4 * (pt.n == 1 ? 4 : 1);
			for (uint32_t at = 0; at < size; at += step_in) {
				const uint32_t n = size - at < step_in ? size - at : step_in;
				for (int i = 0; i < pt.n; i++) {
					if (!s[i].read(part.data(), n)) return fail(roms[pt.first + i].name);
					if (pt.n == 1) memcpy(mix.data(), part.data(), n);
					else for (uint32_t k = 0; k < n; k += pt.width)
						memcpy(&mix[k * pt.n + i * pt.width], &part[k], pt.width);
				}
				if (o.swap16)
					for (uint32_t k = 0; k + 1 < n; k += 2) { const uint8_t t = mix[k]; mix[k] = mix[k + 1]; mix[k + 1] = t; }
				if (!w.write(mix.data(), n * pt.n)) return fail(o.name);
				step(o.name, n * pt.n);
			}
		}
		if (extended && o.extra)
			if (const Entry *e = by_name(all, o.extra))
				if (!append(w, o.name, *e, o.extra_size)) return fail(o.extra);
		if (!w.finish()) return fail(o.name);
	}
	if (extended) {
		Writer w;
		if (!w.open(std::string(outdir) + "/progx.bin") || (progx && !append(w, "progx.bin", *progx, 0x100000)) || !w.finish()) return fail("progx.bin");
	}
	return std::string();
}

// MAME-romset (zips) omzetten naar de platte bestanden voor de kern, op de GameCube zelf.
// Zelfde uitkomst als tools/romprep.py; host/romsettool.cpp controleert dat op de pc.
#pragma once
#include <cstdint>
#include <string>

// file: uitvoerbestand; done/total in KB over de hele set
typedef void (*RomProgress)(const char *file, uint32_t done_kb, uint32_t total_kb);

/// Staan alle bestanden van de set in 'dir'? (extended: de set met extra banen van vr-complete)
bool romset_present(const char *dir, bool extended);
/// extended dekt twee opbouwen: de 32X-set (met vrx-program.bin) en de Saturn-set (alleen gepatchte
/// MAME-ROM's; krijgt een lege progx.bin).
/// Staat er minstens een zip in 'romdir'?
bool romset_has_zips(const char *romdir);
/// Zet de zips uit 'romdir' om naar 'outdir'. Leeg: gelukt; anders de melding (Engels).
std::string romset_build(const char *romdir, const char *outdir, bool extended, RomProgress progress);

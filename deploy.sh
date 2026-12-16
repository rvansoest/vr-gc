#!/bin/sh
# Zet het programma op een aangekoppelde SD-kaart: ./deploy.sh /pad/naar/sd
# De spelbestanden maakt de GameCube zelf uit de zips in apps/vrbench/roms/ (extra banen: roms/extended/).
# Staan er al omgezette bestanden in data/ (van tools/romprep.py), dan gaan die mee. Nooit verspreiden.
set -e
cd "$(dirname "$0")"
[ -d "$1" ] || { echo "gebruik: $0 /pad/naar/sd" >&2; exit 1; }
APP="$1/apps/vrbench"
mkdir -p "$APP/roms/extended" "$APP/roms/saturn"
if [ -f data/prog.bin ]; then
	mkdir -p "$APP/data"
	for f in prog boot bank tgpprog tgptab tgpdata eeprom poly snd pcm1 pcm2; do cp -v "data/$f.bin" "$APP/data/"; done
fi
if [ -f data/pack32x/progx.bin ]; then   # extra banen (zie README)
	mkdir -p "$APP/pack"
	for f in prog progx boot bank tgpprog tgptab tgpdata eeprom poly snd pcm1 pcm2; do cp -v "data/pack32x/$f.bin" "$APP/pack/"; done
fi
if [ -f data/packsat/progx.bin ]; then   # Saturn-banen
	mkdir -p "$APP/saturn"
	for f in prog progx boot bank tgpprog tgptab tgpdata eeprom poly snd pcm1 pcm2; do cp -v "data/packsat/$f.bin" "$APP/saturn/"; done
fi
cp -v vrbench.dol "$APP/game.dol"
cp -v loader/loader.dol "$APP/default.dol"
cp -v opening.bnr "$APP/opening.bnr"
sync

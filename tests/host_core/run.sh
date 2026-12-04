#!/bin/sh
# Tes inti emulasi di PC (bukan di Symbian). Jalankan dari folder ini.
set -e
S=../../src
python3 asm.py
for f in gba_memory arm7tdmi gba_ppu gba_apu; do
  g++ -std=c++11 -fpermissive -Wno-narrowing -Ishim -I$S -c $S/$f.cc -o $f.o
done
g++ -std=c++11 -fpermissive -Wno-narrowing -Ishim -I$S test.cpp gba_memory.o arm7tdmi.o gba_ppu.o gba_apu.o -o t
./t
g++ -std=c++11 -fpermissive -Wno-narrowing -Ishim -I$S apu_test.cpp gba_memory.o arm7tdmi.o gba_ppu.o gba_apu.o -o apu_t
./apu_t

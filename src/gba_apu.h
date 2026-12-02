
#ifndef NGBA_GBA_APU_H
#define NGBA_GBA_APU_H

#include <e32std.h>

// Emulasi suara GBA: 4 kanal PSG (kotak 1 & 2, wave, noise) dan
// Direct Sound A/B (FIFO 8-bit yang diumpan timer 0/1 + DMA).
//
// Hasil mixing disimpan di ring buffer 16-bit; backend audio Symbian
// mengambilnya dengan NgbaApuRead().

// Laju sampel keluaran (Hz). Default 32000.
const TInt KNgbaApuSampleRate = 32000;

void NgbaApuReset();

// ETrue: hasil suara dihasilkan (butuh CPU). EFalse: hanya menjaga FIFO
// dan permintaan DMA tetap berjalan tanpa menghasilkan sampel.
void NgbaApuSetMixEnabled(TBool aEnabled);
TBool NgbaApuMixEnabled();

// Volume utama 0..100 (persen).
void NgbaApuSetVolume(TInt aPercent);
TInt NgbaApuVolume();

// ETrue = stereo (2 kanal), EFalse = mono (1 kanal).
void NgbaApuSetStereo(TBool aStereo);
TBool NgbaApuStereo();

// Dipanggil dari memori saat register 0x04000060-0x040000A7 ditulis
// (setelah nilainya disimpan di I/O). aOffset relatif ke 0x04000000.
void NgbaApuWrite(TUint32 aOffset, TUint8 aValue);

// Pembacaan register suara khusus: SOUNDCNT_X (0x84) dan WAVE RAM.
TBool NgbaApuReadSpecial(TUint32 aOffset, TUint8& aValue);

// Memajukan waktu APU sebanyak aCycles siklus CPU (16.78 MHz).
void NgbaApuAdvance(TInt aCycles);

// Timer 0/1 overflow (memberi data ke FIFO A/B yang memakai timer itu).
void NgbaApuTimerOverflow(TInt aTimer);

// Mengambil aFrames frame dari ring buffer ke aDest. Mono: 1 sampel per
// frame, stereo: 2 sampel (kiri, kanan). Mengembalikan jumlah frame yang
// benar-benar diambil; sisanya diisi nol.
TInt NgbaApuRead(TInt16* aDest, TInt aFrames);

// Jumlah frame yang tersedia di ring buffer.
TInt NgbaApuBufferedFrames();

#endif

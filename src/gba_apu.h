
#ifndef NGBA_GBA_APU_H
#define NGBA_GBA_APU_H

#include <e32std.h>

// ---------------------------------------------------------
// APU (suara) GBA buatan sendiri.
//
//  - 4 kanal PSG: 2 gelombang persegi (kanal 1 dengan sweep),
//    kanal wave (RAM 2x16 byte) dan kanal noise.
//  - 2 kanal Direct Sound (FIFO A dan B) yang dijalankan oleh
//    Timer 0/1 dan diisi ulang lewat DMA 1/2 (timing "special").
//  - Mixer dengan SOUNDBIAS, volume pengguna 0-100 dan
//    keluaran mono atau stereo.
//
// Hasil mixing ditulis ke ring buffer 16-bit stereo (L,R,L,R...)
// pada KNgbaApuSampleRate Hz. Thread audio (audio_out.cc) membaca
// ring buffer itu dengan NgbaApuReadFrames().
// ---------------------------------------------------------

// Laju sampel keluaran. 22050 Hz didukung semua stream audio Symbian
// dan jauh lebih ringan bagi CPU ponsel dibanding 32768/44100 Hz.
const TInt KNgbaApuSampleRate = 22050;

// Menyetel ulang seluruh keadaan APU (register, FIFO, kanal PSG, ring
// buffer). Pengaturan pengguna (volume, mono/stereo) tidak ikut berubah.
void NgbaApuReset();

// Akses register suara. aOffset = alamat - 0x04000000 (0x60-0xA7).
void NgbaApuWrite8(TUint32 aOffset, TUint8 aValue);
TUint8 NgbaApuRead8(TUint32 aOffset);

// Timer 0/1 overflow aCount kali selama potongan waktu yang sedang
// diproses. aFirstCycle = siklus (dari awal potongan) overflow pertama,
// aPeriodCycles = jarak antar overflow. Dipanggil oleh timer GBA.
void NgbaApuTimerOverflow(
    TInt aTimer,
    TInt aCount,
    TInt aFirstCycle,
    TInt aPeriodCycles
);

// Memajukan waktu APU sebanyak aCycles siklus CPU (16.78 MHz).
// Dipanggil sekali per potongan waktu setelah timer dimajukan.
void NgbaApuAdvance(TInt aCycles);

// --------------------------------------------------
// PENGATURAN PENGGUNA
// --------------------------------------------------

// ETrue = hasil mixing ditulis ke ring buffer (ada perangkat keluaran
// yang membacanya). EFalse = sampel tidak dihitung sama sekali (hemat
// CPU); FIFO dan DMA suara tetap berjalan agar game tidak terganggu.
void NgbaApuSetOutputActive(TBool aActive);
TBool NgbaApuOutputActive();

// Volume 0-100 (persen).
void NgbaApuSetVolume(TInt aPercent);
TInt NgbaApuVolume();

// ETrue = stereo, EFalse = mono (kiri dan kanan digabung).
void NgbaApuSetStereo(TBool aStereo);
TBool NgbaApuStereo();

// --------------------------------------------------
// RING BUFFER (producer: emulator, consumer: thread audio)
// --------------------------------------------------

// Menyalin sampai aFrames frame (tiap frame = 2 x TInt16) ke aDest.
// Mengembalikan jumlah frame yang tersedia dan disalin.
TInt NgbaApuReadFrames(TInt16* aDest, TInt aFrames);

// Jumlah frame yang sedang menunggu di ring buffer.
TInt NgbaApuBufferedFrames();

// Membuang sisa isi ring buffer.
void NgbaApuFlush();

// Membuang frame terlama sampai tersisa paling banyak aKeepFrames.
// Dipakai thread audio agar suara tidak tertinggal dari gambar.
void NgbaApuTrimTo(TInt aKeepFrames);

// Status singkat untuk diagnosa/log: bit0 = master on, bit1..4 = kanal
// PSG aktif, bit8 = FIFO A berisi data, bit9 = FIFO B berisi data.
TUint32 NgbaApuStatus();

#endif // NGBA_GBA_APU_H

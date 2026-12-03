
#ifndef NGBA_AUDIO_OUT_H
#define NGBA_AUDIO_OUT_H

#include <e32std.h>

// ---------------------------------------------------------
// Keluaran audio ke speaker/headset Symbian.
//
// Thread audio terpisah membuka stream PCM 16-bit stereo 22050 Hz
// (CMdaAudioOutputStream) lalu terus mengisinya dari ring buffer APU.
// Thread ini dipisah dari thread emulator supaya:
//   - emulator tidak perlu Active Scheduler / cleanup stack,
//   - kegagalan audio tidak menjatuhkan emulator.
//
// Bila build dibuat tanpa backend (NGBA_AUDIO_OUT tidak didefinisikan),
// semua fungsi tetap ada tetapi NgbaAudioOutStart() mengembalikan
// KErrNotSupported dan emulator berjalan tanpa suara.
// ---------------------------------------------------------

enum TNgbaAudioState
{
    ENgbaAudioStopped = 0,
    ENgbaAudioStarting,
    ENgbaAudioRunning,
    ENgbaAudioFailed
};

// ETrue bila build ini berisi backend audio.
TBool NgbaAudioOutBackendAvailable();

// Memulai thread audio (tidak menunggu sampai stream siap).
TInt NgbaAudioOutStart();

// Menghentikan thread audio dan menutup stream.
void NgbaAudioOutStop();

// Status saat ini; juga mendeteksi thread yang mati mendadak.
TInt NgbaAudioOutState();

// Kode kesalahan terakhir (0 = tidak ada).
TInt NgbaAudioOutLastError();

#endif // NGBA_AUDIO_OUT_H

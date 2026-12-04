
#ifndef NGBA_GBA_AUDIO_OUT_H
#define NGBA_GBA_AUDIO_OUT_H

#include <e32std.h>

// Keluaran suara ke perangkat Symbian (CMdaAudioOutputStream) lewat thread
// audio tersendiri yang menarik sampel dari ring buffer APU.
//
// Backend hanya ada bila dibangun dengan -DNGBA_AUDIO_MMF dan SDK memiliki
// MdaAudioOutputStream.h + mediaclientaudiostream. Bila tidak, semua fungsi
// di bawah tetap ada tetapi NgbaAudioOutAvailable() mengembalikan EFalse.

// ETrue bila build ini membawa backend audio.
TBool NgbaAudioOutAvailable();

// Memulai thread audio. Mengembalikan KErrNone bila thread berhasil dibuat.
TInt NgbaAudioOutStart(TBool aStereo);

// Menghentikan thread audio (menunggu singkat, lalu memaksa bila perlu).
void NgbaAudioOutStop();

// ETrue selama thread audio berjalan.
TBool NgbaAudioOutRunning();

// Kode error terakhir dari thread audio (KErrNone bila baik).
TInt NgbaAudioOutLastError();

#endif

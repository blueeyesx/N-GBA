#include "audio_out.h"

// Backend audio Symbian dinonaktifkan sementara untuk pemulihan
// kompatibilitas startup Nokia E6 / Symbian Anna.
// Tidak ada dependensi MDA/MediaClient pada executable ini.

TBool NgbaAudioOutBackendAvailable()
{
    return EFalse;
}

TInt NgbaAudioOutStart()
{
    return KErrNotSupported;
}

void NgbaAudioOutStop()
{
}

TInt NgbaAudioOutState()
{
    return ENgbaAudioStopped;
}

TInt NgbaAudioOutLastError()
{
    return KErrNotSupported;
}

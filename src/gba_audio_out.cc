
#include "gba_audio_out.h"
#include "gba_apu.h"

#ifdef NGBA_AUDIO_MMF

#include <e32base.h>

#if __has_include(<MdaAudioOutputStream.h>)
#include <MdaAudioOutputStream.h>
#elif __has_include(<mdaaudiooutputstream.h>)
#include <mdaaudiooutputstream.h>
#else
#undef NGBA_AUDIO_MMF
#endif

#endif

#ifdef NGBA_AUDIO_MMF

namespace
{
    // 1024 frame @ 32 kHz = 32 ms per buffer, 3 buffer berantai.
    const TInt KFramesPerBuffer = 1024;
    const TInt KBufferCount = 3;

    TInt16 gBuffers[KBufferCount][KFramesPerBuffer * 2];

    RThread gThread;
    volatile TBool gThreadActive = EFalse;
    volatile TBool gStopRequested = EFalse;
    volatile TBool gThreadDone = EFalse;
    volatile TInt gLastError = KErrNone;
    volatile TBool gStereoRequested = ETrue;

    class CNgbaStream : public CBase, public MMdaAudioOutputStreamCallback
    {
    public:
        CNgbaStream(TBool aStereo)
            : iStereo(aStereo)
        {
        }

        ~CNgbaStream()
        {
            delete iStream;
        }

        // Meninggalkan (leave) bila gagal; thread audio dilindungi
        // sehingga kegagalan tidak mematikan emulator.
        void StartL()
        {
            iStream = CMdaAudioOutputStream::NewL(*this);
            iStream->Open(&iSettings);
        }

        virtual void MaoscOpenComplete(TInt aError)
        {
            if (aError != KErrNone)
            {
                gLastError = aError;
                CActiveScheduler::Stop();
                return;
            }

            iStream->SetAudioPropertiesL(
                TMdaAudioDataSettings::ESampleRate32000Hz,
                iStereo
                    ? TMdaAudioDataSettings::EChannelsStereo
                    : TMdaAudioDataSettings::EChannelsMono
            );

            iStream->SetVolume(iStream->MaxVolume());
            iStream->SetPriority(
                EMdaPriorityNormal,
                EMdaPriorityPreferenceTime
            );

            for (TInt i = 0; i < KBufferCount; ++i)
            {
                Fill(i);
                Write(i);
            }
        }

        virtual void MaoscBufferCopied(TInt aError, const TDesC8& aBuffer)
        {
            if (aError == KErrAbort)
                return;

            if (gStopRequested || aError != KErrNone)
            {
                if (aError != KErrNone)
                    gLastError = aError;

                CActiveScheduler::Stop();
                return;
            }

            // Cari buffer yang baru selesai diputar, isi lagi, tulis lagi.
            for (TInt i = 0; i < KBufferCount; ++i)
            {
                if (aBuffer.Ptr() ==
                    reinterpret_cast<const TUint8*>(gBuffers[i]))
                {
                    Fill(i);
                    Write(i);
                    return;
                }
            }
        }

        virtual void MaoscPlayComplete(TInt aError)
        {
            if (aError != KErrNone && aError != KErrAbort)
                gLastError = aError;

            if (gStopRequested)
                CActiveScheduler::Stop();
        }

    private:
        void Fill(TInt aIndex)
        {
            NgbaApuRead(gBuffers[aIndex], KFramesPerBuffer);
        }

        void Write(TInt aIndex)
        {
            const TInt channels = iStereo ? 2 : 1;

            TPtrC8 data(
                reinterpret_cast<const TUint8*>(gBuffers[aIndex]),
                KFramesPerBuffer * channels * 2
            );

            iStream->WriteL(data);
        }

        CMdaAudioOutputStream* iStream = NULL;
        TMdaAudioDataSettings iSettings;
        TBool iStereo;
    };

    TInt AudioThreadMain(TAny*)
    {
        CTrapCleanup* cleanup = CTrapCleanup::New();

        if (cleanup == NULL)
        {
            gLastError = KErrNoMemory;
            gThreadDone = ETrue;
            return KErrNoMemory;
        }

        CActiveScheduler* scheduler = new CActiveScheduler;

        if (scheduler == NULL)
        {
            gLastError = KErrNoMemory;
            delete cleanup;
            gThreadDone = ETrue;
            return KErrNoMemory;
        }

        CActiveScheduler::Install(scheduler);

        CNgbaStream* stream = new CNgbaStream(gStereoRequested);

        if (stream != NULL)
        {
            stream->StartL();
            CActiveScheduler::Start();
            delete stream;
        }

        delete scheduler;
        delete cleanup;

        gThreadDone = ETrue;
        return KErrNone;
    }
}

TBool NgbaAudioOutAvailable()
{
    return ETrue;
}

TInt NgbaAudioOutStart(TBool aStereo)
{
    if (gThreadActive)
        return KErrNone;

    gStereoRequested = aStereo;
    gStopRequested = EFalse;
    gThreadDone = EFalse;
    gLastError = KErrNone;

    const TInt error = gThread.Create(
        KNullDesC,
        AudioThreadMain,
        0x8000,
        0x20000,
        0x400000,
        NULL
    );

    if (error != KErrNone)
        return error;

    gThread.SetPriority(EPriorityMore);
    gThread.Resume();
    gThreadActive = ETrue;

    return KErrNone;
}

void NgbaAudioOutStop()
{
    if (!gThreadActive)
        return;

    gStopRequested = ETrue;

    // Tunggu thread audio selesai (maks. ~0,6 detik), lalu paksa bila perlu.
    for (TInt i = 0; i < 30 && !gThreadDone; ++i)
        User::After(20000);

    if (!gThreadDone)
        gThread.Kill(KErrNone);

    gThread.Close();
    gThreadActive = EFalse;
}

TBool NgbaAudioOutRunning()
{
    return gThreadActive && !gThreadDone;
}

TInt NgbaAudioOutLastError()
{
    return gLastError;
}

#else  // tanpa backend audio

TBool NgbaAudioOutAvailable() { return EFalse; }
TInt NgbaAudioOutStart(TBool) { return KErrNotSupported; }
void NgbaAudioOutStop() {}
TBool NgbaAudioOutRunning() { return EFalse; }
TInt NgbaAudioOutLastError() { return KErrNotSupported; }

#endif

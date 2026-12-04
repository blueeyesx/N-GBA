
// Backend audio HANYA dikompilasi bila NGBA_AUDIO_OUT didefinisikan secara
// eksplisit (workflow: input "audio" = true). Secara bawaan dimatikan karena
// backend ini membuat .exe mengimpor mediaclientaudiostream.dll saat dimuat;
// bila DLL/ordinal itu tidak cocok di ponsel, aplikasi tidak bisa dibuka sama
// sekali (gagal dimuat sebelum kode berjalan).

#include "audio_out.h"
#include "gba_apu.h"

#include <e32std.h>

#ifdef NGBA_AUDIO_OUT

#include <e32base.h>
#include <mda/common/audio.h>
#include <mdaaudiooutputstream.h>

namespace
{
    // 512 frame = ~23 ms per buffer pada 22050 Hz, 3 buffer berjalan.
    const TInt KChunkFrames = 512;
    const TInt KChunkBytes = KChunkFrames * 4;      // 2 kanal x 16 bit
    const TInt KBufferCount = 3;

    // Bila ring buffer menumpuk lebih dari ini, buang yang terlama agar
    // suara tidak tertinggal dari gambar.
    const TInt KMaxBufferedFrames = KChunkFrames * 4;
    const TInt KKeepBufferedFrames = KChunkFrames * 2;
    const TInt KResumeFrames = KChunkFrames * 2;

    // Batas waktu stream harus siap (dalam tick sistem, ~1 ms per tick
    // atau lebih; dipakai hanya sebagai pengaman).
    const TInt KStartTimeoutMicro = 4000000;

    volatile TInt gState = ENgbaAudioStopped;
    volatile TInt gError = 0;
    volatile TInt gQuit = 0;

    RThread gThread;
    TBool gThreadOpen = EFalse;
    TInt gThreadCounter = 0;
    TTime gStartTime;

    TUint8 gBuffers[KBufferCount][KChunkBytes];

    // Scheduler yang mengabaikan error RunL (tidak ada UI untuk melapor).
    class CQuietScheduler : public CActiveScheduler
    {
    public:
        virtual void Error(TInt) const {}
    };

    class CAudioOut : public CBase, public MMdaAudioOutputStreamCallback
    {
    public:
        CAudioOut()
            : iStream(NULL), iOpen(EFalse), iCursor(0), iRebuffer(ETrue)
        {
            for (TInt i = 0; i < KBufferCount; ++i)
                iDesc[i].Set(gBuffers[i], KChunkBytes);
        }

        virtual ~CAudioOut()
        {
            if (iStream != NULL)
            {
                if (iOpen)
                    iStream->Stop();

                delete iStream;
                iStream = NULL;
            }
        }

        // Membuat stream dan memintanya dibuka. Hasilnya datang lewat
        // MaoscOpenComplete di dalam Active Scheduler.
        void BeginL()
        {
            iStream = CMdaAudioOutputStream::NewL(*this);
            iStream->Open(&iSettings);
        }

        // --- MMdaAudioOutputStreamCallback ---

        virtual void MaoscOpenComplete(TInt aError)
        {
            if (aError != KErrNone)
            {
                Fail(aError);
                return;
            }

            iOpen = ETrue;

            // Stream selalu stereo; pilihan mono dilakukan di mixer APU
            // (kiri = kanan), jadi tidak perlu membuka ulang stream.
            iStream->SetAudioPropertiesL(
                TMdaAudioDataSettings::ESampleRate22050Hz,
                TMdaAudioDataSettings::EChannelsStereo
            );

            // Volume diatur di mixer APU; stream dibiarkan maksimum.
            iStream->SetVolume(iStream->MaxVolume());

            // Beberapa buffer berisi keheningan agar stream langsung berjalan
            // sementara emulator mengisi ring buffer.
            for (TInt i = 0; i < KBufferCount; ++i)
            {
                Mem::FillZ(gBuffers[i], KChunkBytes);
                iStream->WriteL(iDesc[i]);
            }

            iCursor = 0;
            gState = ENgbaAudioRunning;
        }

        virtual void MaoscBufferCopied(TInt aError, const TDesC8&)
        {
            if (gQuit)
            {
                CActiveScheduler::Stop();
                return;
            }

            if (aError == KErrAbort || aError == KErrCancel)
                return;

            if (aError != KErrNone)
            {
                Fail(aError);
                return;
            }

            // Buffer selesai dalam urutan yang sama dengan pengirimannya.
            Refill(iCursor);
            iCursor = (iCursor + 1) % KBufferCount;
        }

        virtual void MaoscPlayComplete(TInt aError)
        {
            if (gQuit)
                return;

            if (aError != KErrNone &&
                aError != KErrCancel &&
                aError != KErrAbort)
            {
                Fail(aError);
            }
        }

    private:
        void Fail(TInt aError)
        {
            gError = aError;
            gState = ENgbaAudioFailed;
            CActiveScheduler::Stop();
        }

        // Isi satu buffer dari ring buffer APU lalu kirim ke stream.
        void Refill(TInt aIndex)
        {
            TInt16* dst = reinterpret_cast<TInt16*>(gBuffers[aIndex]);

            if (NgbaApuBufferedFrames() > KMaxBufferedFrames)
                NgbaApuTrimTo(KKeepBufferedFrames);

            const TInt avail = NgbaApuBufferedFrames();

            if (iRebuffer && avail >= KResumeFrames)
                iRebuffer = EFalse;

            if (!iRebuffer && avail < KChunkFrames)
                iRebuffer = ETrue;       // kekurangan data: jeda sebentar

            if (iRebuffer)
                Mem::FillZ(gBuffers[aIndex], KChunkBytes);
            else
                NgbaApuReadFrames(dst, KChunkFrames);

            iStream->WriteL(iDesc[aIndex]);
        }

        CMdaAudioOutputStream* iStream;
        TMdaAudioDataSettings iSettings;
        TPtrC8 iDesc[KBufferCount];
        TBool iOpen;
        TInt iCursor;
        TBool iRebuffer;
    };

    // Titik masuk thread audio.
    TInt AudioThreadEntry(TAny*)
    {
        CTrapCleanup* cleanup = CTrapCleanup::New();

        if (cleanup == NULL)
        {
            gError = KErrNoMemory;
            gState = ENgbaAudioFailed;
            return KErrNoMemory;
        }

        CQuietScheduler* scheduler = new CQuietScheduler;

        if (scheduler == NULL)
        {
            gError = KErrNoMemory;
            gState = ENgbaAudioFailed;
            delete cleanup;
            return KErrNoMemory;
        }

        CActiveScheduler::Install(scheduler);

        CAudioOut* out = new CAudioOut;

        if (out == NULL)
        {
            gError = KErrNoMemory;
            gState = ENgbaAudioFailed;
        }
        else
        {
            out->BeginL();

            // Berjalan sampai Fail() atau permintaan berhenti.
            CActiveScheduler::Start();

            delete out;
        }

        delete scheduler;
        delete cleanup;

        return KErrNone;
    }
}

TBool NgbaAudioOutBackendAvailable()
{
    return ETrue;
}

TInt NgbaAudioOutStart()
{
    if (gThreadOpen)
    {
        // Sudah berjalan, atau sudah gagal (jangan dicoba berulang kali).
        return (gState == ENgbaAudioFailed) ? gError : KErrNone;
    }

    gQuit = 0;
    gError = 0;
    gState = ENgbaAudioStarting;

    TBuf<24> name;
    name.Copy(_L("NgbaAudio"));
    name.AppendNum(++gThreadCounter);

    const TInt result = gThread.Create(
        name,
        AudioThreadEntry,
        0x8000,         // stack 32 KB
        0x20000,        // heap awal 128 KB
        0x200000,       // heap maksimum 2 MB
        NULL
    );

    if (result != KErrNone)
    {
        gError = result;
        gState = ENgbaAudioFailed;
        return result;
    }

    gThread.SetPriority(EPriorityMore);
    gStartTime.UniversalTime();
    gThreadOpen = ETrue;
    gThread.Resume();

    return KErrNone;
}

void NgbaAudioOutStop()
{
    if (!gThreadOpen)
    {
        gState = ENgbaAudioStopped;
        return;
    }

    gQuit = 1;

    // Tunggu thread selesai sendiri (maksimal ~0,6 detik).
    for (TInt i = 0; i < 30; ++i)
    {
        if (gThread.ExitType() != EExitPending)
            break;

        User::After(TTimeIntervalMicroSeconds32(20000));
    }

    if (gThread.ExitType() == EExitPending)
        gThread.Kill(KErrAbort);

    gThread.Close();
    gThreadOpen = EFalse;

    if (gState != ENgbaAudioFailed)
        gState = ENgbaAudioStopped;
}

TInt NgbaAudioOutState()
{
    if (!gThreadOpen)
        return gState;

    // Thread mati mendadak (panic) sebelum Stop().
    if (gThread.ExitType() != EExitPending && gState != ENgbaAudioFailed)
    {
        gError = (gThread.ExitReason() != 0) ? gThread.ExitReason() : KErrGeneral;
        gState = ENgbaAudioFailed;
    }

    // Pengaman: stream tak kunjung siap.
    if (gState == ENgbaAudioStarting)
    {
        TTime now;
        now.UniversalTime();

        const TInt elapsed =
            I64INT(now.MicroSecondsFrom(gStartTime).Int64());

        if (elapsed > KStartTimeoutMicro)
        {
            gError = KErrTimedOut;
            gState = ENgbaAudioFailed;
        }
    }

    return gState;
}

TInt NgbaAudioOutLastError()
{
    return gError;
}

#else // !NGBA_AUDIO_OUT

// Build tanpa backend audio: emulasi suara tetap ada, keluarannya tidak.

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

#endif // NGBA_AUDIO_OUT

#include "gba_audio_output.h"
#include "gba_audio.h"

#include <e32base.h>
#include <mda/common/audio.h>
#include <mdaaudiooutputstream.h>

namespace
{
    class CNgbaAudioOutput : public CBase,
                             public MMdaAudioOutputStreamCallback
    {
    public:
        static CNgbaAudioOutput* NewL()
        {
            return new (ELeave) CNgbaAudioOutput();
        }

        ~CNgbaAudioOutput()
        {
            delete iStream;
        }

        void StartL()
        {
            iStream = CMdaAudioOutputStream::NewL(*this);
            User::LeaveIfError(iStream->KeepOpenAtEnd());

            iSettings.iSampleRate =
                TMdaAudioDataSettings::ESampleRate22050Hz;
            iSettings.iChannels =
                TMdaAudioDataSettings::EChannelsStereo;

            iStream->Open(&iSettings);
        }

        void StopAndWait()
        {
            iStopRequested = ETrue;

            if (iOpened && !iFinished) {
                RequestStreamStop();
            }

            // Dispatch ready callbacks on the GUI thread. Never stop the
            // application's shared active scheduler from an audio callback.
            while (!iFinished) {
                User::WaitForAnyRequest();

                TInt schedulerError = KErrNone;
                while (CActiveScheduler::RunIfReady(
                    schedulerError,
                    CActive::EPriorityIdle
                )) {
                }

                if (schedulerError != KErrNone) {
                    iError = schedulerError;
                    iFinished = ETrue;
                }
            }
        }

        TBool Finished() const
        {
            return iFinished;
        }

        void MaoscOpenComplete(TInt aError)
        {
            if (aError != KErrNone) {
                iError = aError;
                iFinished = ETrue;
                return;
            }

            iOpened = ETrue;
            iStream->SetVolume(iStream->MaxVolume() / 2);

            if (iStopRequested) {
                RequestStreamStop();
            }
            else {
                WriteNextBuffer();
            }
        }

        void MaoscBufferCopied(TInt aError, const TDesC8&)
        {
            if (aError != KErrNone) {
                iError = aError;
                iFinished = ETrue;
                return;
            }

            if (iStopRequested) {
                RequestStreamStop();
            }
            else {
                WriteNextBuffer();
            }
        }

        void MaoscPlayComplete(TInt aError)
        {
            if (aError != KErrNone && aError != KErrUnderflow) {
                iError = aError;
            }

            iFinished = ETrue;
        }

    private:
        CNgbaAudioOutput()
            : iStream(NULL),
              iOpened(EFalse),
              iStopRequested(EFalse),
              iStopSent(EFalse),
              iFinished(EFalse),
              iError(KErrNone)
        {
            iBuffer.Zero();
        }

        void RequestStreamStop()
        {
            if (iStopSent || iFinished) {
                return;
            }

            iStopSent = ETrue;
            const TInt error = iStream->RequestStop();

            if (error != KErrNone) {
                iError = error;
                iFinished = ETrue;
            }
        }

        void WriteNextBuffer()
        {
            TInt16 pcm[2048];
            const TInt frames = NgbaAudioReadPcm(pcm, 1024);

            for (TInt i = frames * 2; i < 2048; ++i) {
                pcm[i] = 0;
            }

            iBuffer.Zero();

            for (TInt i = 0; i < 2048; ++i) {
                const TUint16 value =
                    static_cast<TUint16>(pcm[i]);

                iBuffer.Append(static_cast<TUint8>(value & 0xFFu));
                iBuffer.Append(static_cast<TUint8>(value >> 8));
            }

            TRAPD(error, iStream->WriteL(iBuffer));

            if (error != KErrNone) {
                iError = error;
                RequestStreamStop();
            }
        }

    private:
        CMdaAudioOutputStream* iStream;
        TMdaAudioDataSettings iSettings;
        TBuf8<4096> iBuffer;
        TBool iOpened;
        TBool iStopRequested;
        TBool iStopSent;
        TBool iFinished;
        TInt iError;
    };

    CNgbaAudioOutput* gAudioOutput = NULL;
}

TInt NgbaAudioOutputStart()
{
    if (gAudioOutput != NULL) {
        if (!gAudioOutput->Finished()) {
            return KErrNone;
        }

        delete gAudioOutput;
        gAudioOutput = NULL;
    }

    TRAPD(error,
        gAudioOutput = CNgbaAudioOutput::NewL();
        gAudioOutput->StartL();
    );

    if (error != KErrNone) {
        delete gAudioOutput;
        gAudioOutput = NULL;
    }

    return error;
}

void NgbaAudioOutputShutdown()
{
    if (gAudioOutput == NULL) {
        return;
    }

    gAudioOutput->StopAndWait();
    delete gAudioOutput;
    gAudioOutput = NULL;
}

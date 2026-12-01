#include <thread>

#include <e32base.h>
#include <mda/common/audio.h>
#include <mdaaudiooutputstream.h>

#include "window_server.h"
#include "gba_audio.h"

namespace
{
    volatile TInt gAudioStopRequested = 0;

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
            if (iPoll != NULL)
            {
                iPoll->Cancel();
                delete iPoll;
            }
            delete iStream;
        }

        void StartL()
        {
            iPoll = CPeriodic::NewL(CActive::EPriorityLow);
            iPoll->Start(
                TTimeIntervalMicroSeconds32(100000),
                TTimeIntervalMicroSeconds32(100000),
                TCallBack(PollStopRequest, this)
            );

            iStream = CMdaAudioOutputStream::NewL(*this);
            User::LeaveIfError(iStream->KeepOpenAtEnd());

            iSettings.iSampleRate =
                TMdaAudioDataSettings::ESampleRate22050Hz;
            iSettings.iChannels =
                TMdaAudioDataSettings::EChannelsStereo;

            iStream->Open(&iSettings);
        }

        void MaoscOpenComplete(TInt aError)
        {
            if (aError != KErrNone)
            {
                iError = aError;
                CActiveScheduler::Stop();
                return;
            }

            iOpened = ETrue;
            iStream->SetVolume(iStream->MaxVolume() / 2);
            WriteNextBuffer();
        }

        void MaoscBufferCopied(TInt aError, const TDesC8&)
        {
            if (aError != KErrNone)
            {
                iError = aError;
                CActiveScheduler::Stop();
                return;
            }

            if (gAudioStopRequested)
            {
                RequestStreamStop();
                return;
            }

            WriteNextBuffer();
        }

        void MaoscPlayComplete(TInt aError)
        {
            if (aError != KErrNone && aError != KErrUnderflow)
                iError = aError;
            CActiveScheduler::Stop();
        }

        TInt Error() const
        {
            return iError;
        }

    private:
        CNgbaAudioOutput()
            : iStream(NULL),
              iPoll(NULL),
              iOpened(EFalse),
              iStopSent(EFalse),
              iError(KErrNone)
        {
            iBuffer.Zero();
        }

        static TInt PollStopRequest(TAny* aSelf)
        {
            CNgbaAudioOutput* self =
                static_cast<CNgbaAudioOutput*>(aSelf);

            if (gAudioStopRequested && !self->iStopSent)
            {
                if (self->iOpened)
                    self->RequestStreamStop();
                else
                    CActiveScheduler::Stop();
            }

            return 1;
        }

        void RequestStreamStop()
        {
            if (iStopSent)
                return;

            iStopSent = ETrue;
            if (iStream == NULL ||
                iStream->RequestStop() != KErrNone)
            {
                CActiveScheduler::Stop();
            }
        }

        void WriteNextBuffer()
        {
            TInt16 pcm[2048];
            const TInt frames = NgbaAudioReadPcm(pcm, 1024);

            for (TInt i = frames * 2; i < 2048; ++i)
                pcm[i] = 0;

            iBuffer.Zero();
            for (TInt i = 0; i < 2048; ++i)
            {
                const TUint16 value =
                    static_cast<TUint16>(pcm[i]);

                iBuffer.Append(static_cast<TUint8>(value & 0xFFu));
                iBuffer.Append(static_cast<TUint8>(value >> 8));
            }

            TRAPD(error, iStream->WriteL(iBuffer));
            if (error != KErrNone)
            {
                iError = error;
                CActiveScheduler::Stop();
            }
        }

    private:
        CMdaAudioOutputStream* iStream;
        CPeriodic* iPoll;
        TMdaAudioDataSettings iSettings;
        TBuf8<4096> iBuffer;
        TBool iOpened;
        TBool iStopSent;
        TInt iError;
    };

    TInt RunAudioOutputThread()
    {
        CActiveScheduler* scheduler = new CActiveScheduler;
        if (scheduler == NULL)
            return KErrNoMemory;

        CActiveScheduler::Install(scheduler);

        CNgbaAudioOutput* output = NULL;
        TRAPD(error, output = CNgbaAudioOutput::NewL());

        if (error == KErrNone)
            TRAP(error, output->StartL(); CActiveScheduler::Start());

        delete output;
        CActiveScheduler::Install(NULL);
        delete scheduler;
        return error;
    }
}

void NgbaAudioOutputRequestStop()
{
    gAudioStopRequested = 1;
}

int main()
{
    gAudioStopRequested = 0;

    std::thread audioThread([]() {
        RunAudioOutputThread();
    });

    int result = 0;
    std::thread windowServerThread([&result]() {
        result = GuiWindowServerMain();
    });

    windowServerThread.join();

    NgbaAudioOutputRequestStop();
    audioThread.join();

    return result;
}

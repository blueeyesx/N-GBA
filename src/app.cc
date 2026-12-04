#include "window_server.h"
#include "gba_audio_output.h"

#include <e32base.h>
#include <e32std.h>

// Audio runs on its own Symbian thread because the MDA output stream
// requires an active scheduler and must not block the Window Server.
static TInt NgbaAudioThreadEntry(TAny*)
{
    return NgbaAudioOutputThread();
}

int main()
{
    RThread audioThread;
    TBool audioThreadStarted = EFalse;
    TRequestStatus audioThreadStatus;

    // Audio is optional: if the device cannot open the output stream,
    // the GUI must still start normally.
    const TInt createError = audioThread.Create(
        _L("N-GBA-Audio"),
        NgbaAudioThreadEntry,
        16384,
        0x1000,
        0x10000,
        NULL
    );

    if (createError == KErrNone)
    {
        audioThread.Logon(audioThreadStatus);
        audioThread.Resume();
        audioThreadStarted = ETrue;
    }

    const TInt guiResult = GuiWindowServerMain();

    if (audioThreadStarted)
    {
        // Ask the audio active scheduler to stop its stream and exit.
        NgbaAudioOutputRequestStop();
        User::WaitForRequest(audioThreadStatus);
        audioThread.Close();
    }

    return guiResult;
}

#include "window_server.h"
#include "gba_audio_output.h"

#include <e32base.h>
#include <e32std.h>

namespace
{
    TInt AudioThreadEntry(TAny*)
    {
        return NgbaAudioOutputThread();
    }
}

int main()
{
    RThread audioThread;
    TRequestStatus audioExitStatus;
    TBool audioStarted = EFalse;

    // Run MDA Audio Stream on a native Symbian thread. The GUI remains
    // on the process main thread, which is required by the Window Server.
    const TInt createError = audioThread.Create(
        _L("N-GBA-Audio"),
        AudioThreadEntry,
        0x8000,
        0x10000,
        0x40000,
        NULL,
        EOwnerProcess
    );

    if (createError == KErrNone)
    {
        audioThread.Logon(audioExitStatus);
        audioThread.SetPriority(EPriorityNormal);
        audioThread.Resume();
        audioStarted = ETrue;
    }

    const TInt result = GuiWindowServerMain();

    if (audioStarted)
    {
        NgbaAudioOutputRequestStop();

        // The audio worker's periodic stop check exits its own active
        // scheduler and performs normal MDA stream cleanup.
        User::WaitForRequest(audioExitStatus);
        audioThread.Close();
    }

    return result;
}

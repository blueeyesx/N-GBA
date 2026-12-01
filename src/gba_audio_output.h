#ifndef NGBA_GBA_AUDIO_OUTPUT_H
#define NGBA_GBA_AUDIO_OUTPUT_H

#include <e32std.h>

// Runs the Symbian MDA audio stream on its own active-scheduler thread.
TInt NgbaAudioOutputThread();
void NgbaAudioOutputRequestStop();

#endif

#ifndef NGBA_GBA_AUDIO_OUTPUT_H
#define NGBA_GBA_AUDIO_OUTPUT_H

#include <e32std.h>

// Start and stop MDA audio on the GUI thread's installed active scheduler.
// The GUI event loop remains responsible for dispatching audio callbacks.
TInt NgbaAudioOutputStart();
void NgbaAudioOutputShutdown();

#endif

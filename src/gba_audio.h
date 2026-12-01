#ifndef NGBA_GBA_AUDIO_H
#define NGBA_GBA_AUDIO_H

#include <e32std.h>

// PSG sound unit: four legacy GBA channels. Output is signed stereo PCM16.
void NgbaAudioReset();
TUint8 NgbaAudioReadIo8(TUint32 aAddress);
void NgbaAudioWriteIo8(TUint32 aAddress, TUint8 aValue);
void NgbaAudioTickCycles(TInt aCycles);

// Direct Sound FIFO write path. Each byte write appends one signed PCM sample.
void NgbaAudioWriteFifo8(TUint32 aAddress, TUint8 aValue);
void NgbaAudioTimerOverflow(TInt aTimer);
TBool NgbaAudioFifoNeedsDma(TInt aFifo);
void NgbaAudioFifoDmaWrite32(TInt aFifo, TUint32 aValue);

// Reads and removes up to aMaxFrames stereo frames from the PCM ring.
TInt NgbaAudioReadPcm(TInt16* aDestInterleaved, TInt aMaxFrames);
TInt NgbaAudioQueuedFrames();

#endif

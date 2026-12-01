#include <thread>

#include "window_server.h"
#include "gba_audio_output.h"

int main()
{
    int result = 0;

    std::thread audioThread([]() {
        NgbaAudioOutputThread();
    });

    std::thread windowServerThread([&result]() {
        result = GuiWindowServerMain();
    });

    windowServerThread.join();

    NgbaAudioOutputRequestStop();
    audioThread.join();

    return result;
}

#include "window_server.h"

// Keep the Symbian GUI entry point on the process main thread.
// Audio output remains disabled until its native Symbian lifecycle
// can be integrated without affecting application startup.
int main()
{
    return GuiWindowServerMain();
}

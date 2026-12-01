#include "window_server.h"

// Keep the Symbian GUI entry point on the process main thread.
// The MDA audio worker is temporarily not started until its Symbian
// thread lifecycle is implemented without std::thread.
int main()
{
    return GuiWindowServerMain();
}

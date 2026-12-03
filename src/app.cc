#include "window_server.h"

// Symbian Window Server dijalankan pada thread aplikasi utama.
// Jangan membuat std::thread: target SDK Nokia E6 tidak memerlukan
// thread tambahan untuk menjalankan event loop Window Server.
int main()
{
    return GuiWindowServerMain();
}

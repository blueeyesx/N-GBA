#include "ui.h"

namespace {
int NoFeature(void*) { return 0; }
}

int main() {
  return classic_demo_ui::Show(
      _L("N-GBA WINDOW TEST"),
      _L("Window Server startup test. No audio code is linked."),
      _L("GUI ONLY - NO MDA IMPORT"),
      _L("WINDOW SERVER OK"), &NoFeature, nullptr);
}

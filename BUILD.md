# Build N-GBA

## Native Symbian build

The active device build is driven by `.github/workflows/ngba-native-gui.yml`. It targets Nokia E6 / Symbian Anna ARMv6 and builds the native N-GBA application using the configured Symbian toolchain.

Push changes to the source files covered by the workflow, then check the GitHub Actions run and its uploaded build artifact before installing it on the device.

## Emulator implementation

N-GBA contains its own native GBA implementation. It does not fetch, build, link or require mGBA. The principal emulator and display sources are under `src/`, including the ARM7TDMI CPU, GBA memory, PPU, ROM loader and Symbian screen view.

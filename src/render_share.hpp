#pragma once
// One Direct3D device for every module that draws on the core's UI thread (panel, tray, launcher). Each device costs the
// vendor driver its own worker threads and memory (measured with NVIDIA, 22.10.2026: one device per module gave the core
// 71 driver threads and 96 MB private memory). The core exports the slot (`ShellarchyDeviceShare`); render::Device fills
// and counts it. A host without the export (standalone exes, test hosts) and any other thread (the wallpaper thread) get a
// device of their own, as before.
#include <windows.h>
namespace rendershare {
struct Slot {
    void* d3d = nullptr;     // ID3D11Device, one reference held for the users below
    unsigned users = 0;      // render::Device objects drawing on it
    unsigned generation = 0; // grows when the slot drops a device (removed, or no users left)
    DWORD thread = 0;        // the only thread that may use the slot
};
using SlotFn = Slot* (*)();
} // namespace rendershare

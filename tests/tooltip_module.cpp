// A stand-in for a module DLL (tray.dll, panel.dll) that owns a ui::Tooltip. crash.cpp builds this file twice (tip-a.dll,
// tip-b.dll), loads both into one process like the core loads its modules, and unloads the first one.
#include "../src/ui_tooltip.hpp"
static ui::Tooltip tip;
static render::Device device;
static ui::Style style;
// Starts the hover delay of a tooltip, which creates its card window.
extern "C" __declspec(dllexport) void Hover() { tip.hover(device, style, L"x", RECT{0, 0, 10, 10}, ui::TipSide::Below); }
extern "C" __declspec(dllexport) void Drop() { tip.destroy(); }
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }

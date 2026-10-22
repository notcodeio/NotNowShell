#include "suite_lock.hpp"
#include "../src/windows.cpp"
#include <iostream>
#include <stdexcept>

extern "C" __declspec(dllexport) UINT HostAbiVersion() { return ModuleAbi; }
static unsigned memoryChecks = 0;
static int lastNotice = 0;
static void check(bool condition, const char* message) {
    ++memoryChecks;
    if (!condition) throw std::runtime_error(message);
}
static LRESULT CALLBACK fixture(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == EV_TILING_NOTICE) { lastNotice = int(first & 255); return 0; }
    return DefWindowProcW(window, message, first, second);
}
static void pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
}
static BOOL WINAPI partialReplacement(LPCWSTR original, LPCWSTR, LPCWSTR backup, DWORD, LPVOID, LPVOID) {
    if (!MoveFileExW(original, backup, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return FALSE;
    SetLastError(ERROR_UNABLE_TO_MOVE_REPLACEMENT_2);
    return FALSE;
}
static std::optional<tilememory::Bytes> fileBytes(const std::wstring& path) {
    auto document = tilememory::read(path);
    return document ? tilememory::encode(*document) : std::nullopt;
}
static bool same(const tiletree::Scene& first, const tiletree::Scene& second) {
    if (first.boards.size() != second.boards.size()) return false;
    for (const auto& board : first.boards) {
        auto other = second.board(board.monitor);
        if (!other) return false;
        auto left = board.tree.structure(), right = other->tree.structure();
        if (left.size() != right.size()) return false;
        for (std::size_t index = 0; index < left.size(); ++index)
            if (left[index].window != right[index].window || left[index].axis != right[index].axis || left[index].ratio != right[index].ratio)
                return false;
    }
    return true;
}
#include "tiling_memory_model.hpp"

struct MemoryRuntime {
    HDESK original = nullptr, desktop = nullptr;
    HWND controller = nullptr;
    std::wstring config;
    bool owned = false, started = false;
    std::vector<HWND> windows;
    ~MemoryRuntime() {
        if (started) Stop();
        for (auto window : windows) if (IsWindow(window)) DestroyWindow(window);
        if (controller) DestroyWindow(controller);
        for (auto name : {L"Memory.Controller", L"Memory.A", L"Memory.B", L"Memory.C"})
            UnregisterClassW(name, GetModuleHandleW(nullptr));
        if (desktop) { SetThreadDesktop(original); CloseDesktop(desktop); }
        if (owned) for (auto suffix : {L"", L".log", L".layout-1.bin", L".layout-1.bin.bak", L".layout-2.bin", L".layout-2.bin.bak"})
            DeleteFileW((config + suffix).c_str());
    }
    void attach(HWND window) {
        WINDOWPLACEMENT placement{sizeof(placement)};
        GetWindowPlacement(window, &placement);
        clients.push_back({window, GetCurrentProcessId(), current, false, false, placement});
    }
    HWND create(const wchar_t* windowClass) {
        auto window = CreateWindowExW(0, windowClass, L"PRIVATE DOCUMENT NAME NOT TO SAVE", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                      100, 100, 500, 350, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        check(window != nullptr, "native fixture created");
        windows.push_back(window); attach(window); return window;
    }
};
static void memoryNativeTests() {
    MemoryRuntime runtime;
    wchar_t executable[32768]{};
    GetModuleFileNameW(nullptr, executable, 32768);
    std::wstring root = executable;
    runtime.config = root.substr(0, root.find_last_of(L"\\/")) + L"\\memory-test-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    check(GetFileAttributesW(runtime.config.c_str()) == INVALID_FILE_ATTRIBUTES, "unique profile in selected build directory");
    runtime.owned = true;
    for (auto setting : {std::make_pair(L"layout", L"smart"), std::make_pair(L"smartMinWidth", L"0"),
                         std::make_pair(L"smartMinHeight", L"0"), std::make_pair(L"floatClasses", L""),
                         std::make_pair(L"unfocusedGraceMs", L"0")})
        check(WritePrivateProfileStringW(L"windows", setting.first, setting.second, runtime.config.c_str()), "write test profile");
    WritePrivateProfileStringW(L"modules", L"panel", L"0", runtime.config.c_str());
    WritePrivateProfileStringW(L"keys", L"modifier", L"ctrlalt", runtime.config.c_str());
    runtime.original = GetThreadDesktop(GetCurrentThreadId());
    auto name = L"Shellarchy.MemoryTests." + std::to_wstring(GetCurrentProcessId());
    runtime.desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    check(runtime.desktop && SetThreadDesktop(runtime.desktop), "isolated desktop created");
    for (auto windowClass : {L"Memory.Controller", L"Memory.A", L"Memory.B", L"Memory.C"}) {
        WNDCLASSW definition{};
        definition.lpfnWndProc = fixture; definition.hInstance = GetModuleHandleW(nullptr); definition.lpszClassName = windowClass;
        check(RegisterClassW(&definition) != 0, "register stable fixture class");
    }
    runtime.controller = CreateWindowExW(0, L"Memory.Controller", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                        GetModuleHandleW(nullptr), nullptr);
    Host service{runtime.controller, runtime.config.c_str(), FALSE};
    check(Start(&service), "real module lifecycle starts"); runtime.started = true;
    auto first = runtime.create(L"Memory.A"), second = runtime.create(L"Memory.B");
    refresh(); refresh(); pump();
    auto path = smart::memoryPath();
    action(SaveTilingLayout);
    check(GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES, "disabled by default");
    WritePrivateProfileStringW(L"windows", L"layoutMemory", L"2", runtime.config.c_str());
    action(SaveTilingLayout);
    check(!tilememory::enabled(runtime.config.c_str()) && GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES,
          "invalid experimental toggle cannot enable persistence");
    WritePrivateProfileStringW(L"windows", L"layoutMemory", L"1", runtime.config.c_str());
    WritePrivateProfileStringW(L"windows", L"tiling", L"0", runtime.config.c_str());
    check(!tilememory::enabled(runtime.config.c_str()), "paused tiling suppresses saved-layout actions");
    WritePrivateProfileStringW(L"windows", L"tiling", L"1", runtime.config.c_str());
    WritePrivateProfileStringW(L"modules", L"windows", L"0", runtime.config.c_str());
    check(!tilememory::enabled(runtime.config.c_str()), "disabled windows module suppresses saved-layout actions");
    WritePrivateProfileStringW(L"modules", L"windows", L"1", runtime.config.c_str());
    auto baseline = smart::scene();
    action(SaveTilingLayout); pump();
    auto stored = tilememory::read(path);
    check(stored && lastNotice == 6, "save command persists app selectors and topology");
    auto originalBytes = tilememory::encode(*stored);
    check(stored->selectors.size() == 2 && stored->selectors.front().image.find(L"tiling-memory-tests.exe") != std::wstring::npos,
          "identity contains executable image and class");
    auto privateTitle = std::wstring(L"PRIVATE DOCUMENT NAME NOT TO SAVE");
    tilememory::Bytes titleBytes;
    for (auto unit : privateTitle) { titleBytes.push_back(std::uint8_t(unit)); titleBytes.push_back(0); }
    check(std::search(originalBytes->begin(), originalBytes->end(), titleBytes.begin(), titleBytes.end()) == originalBytes->end(),
          "document title absent from persisted bytes");
    auto monitor = monitorFor(*find(first));
    smart::stateFor(monitor).tree.swap(find(first)->generation, find(second)->generation); refresh();
    auto changed = smart::scene();
    action(RestoreTilingLayout); pump();
    check(lastNotice == 7 && same(smart::scene(), baseline), "restore command applies saved native model");
    action(UndoTiling);
    check(same(smart::scene(), changed), "restoration is undoable");
    auto locked = CreateFileW(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(locked != INVALID_HANDLE_VALUE, "lock saved layout");
    action(SaveTilingLayout); pump();
    check(lastNotice == 8 && same(smart::scene(), changed), "failed replacement leaves model unchanged");
    CloseHandle(locked);
    check(fileBytes(path) == originalBytes, "failed save preserves previous bytes");
    check(tilememory::write(path, *stored) && tilememory::read(path + L".bak").has_value(), "replacement keeps prior backup");
    check(!tilememory::write(path, *stored, partialReplacement) && tilememory::read(path).has_value() &&
              fileBytes(path) == originalBytes,
          "partial replacement failure rolls previous template back from backup");
    auto oldGeneration = find(first)->generation;
    Stop(); runtime.started = false;
    check(Start(&service), "restart module without stale runtime IDs"); runtime.started = true;
    runtime.attach(first); runtime.attach(second); refresh(); refresh();
    check(find(first)->generation != oldGeneration, "restart assigns fresh lifetime");
    smart::stateFor(monitorFor(*find(first))).tree.swap(find(first)->generation, find(second)->generation);
    refresh();
    action(RestoreTilingLayout); pump();
    auto rebound = tilememory::capture(smart::scene(), smart::memoryBindings());
    check(lastNotice == 7 && rebound && tilememory::encode(*rebound) == originalBytes, "disk template restores exact topology after restart");
    auto duplicate = runtime.create(L"Memory.A"); refresh();
    auto ambiguous = smart::scene();
    action(RestoreTilingLayout); pump();
    check(lastNotice == 9 && same(smart::scene(), ambiguous), "an extra identical window never makes restore guess");
    check(tilememory::capture(smart::scene(), smart::memoryBindings()).has_value(), "identical windows capture as separate slots");
    DestroyWindow(duplicate); refresh();
    action(ToggleFloat, second);
    auto floated = smart::scene();
    action(RestoreTilingLayout); pump();
    check(lastNotice == 9 && find(second)->floating && same(smart::scene(), floated), "manual floating wins over saved placement");
    action(ToggleFloat, second);
    auto extra = runtime.create(L"Memory.C"); refresh();
    action(RestoreTilingLayout); pump();
    check(lastNotice == 7 && smart::scene().owner(find(extra)->generation), "unrelated app survives restoration");
    auto beforeCorruption = smart::scene();
    auto damaged = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(damaged != INVALID_HANDLE_VALUE, "open owned template for corruption regression");
    DWORD written = 0;
    auto corrupted = WriteFile(damaged, "bad", 3, &written, nullptr) && written == 3;
    CloseHandle(damaged);
    check(corrupted, "write truncated owned template");
    action(RestoreTilingLayout); pump();
    check(lastNotice == 11 && same(smart::scene(), beforeCorruption), "corrupt disk template never changes native layout");
    check(tilememory::write(path, *stored), "explicit save can replace invalid template");
    action(Workspace + 1); action(SaveTilingLayout); pump();
    check(GetFileAttributesW(smart::memoryPath().c_str()) == INVALID_FILE_ATTRIBUTES && tilememory::read(path).has_value(), "workspace slots are independent");
    action(Workspace); pump();
    WritePrivateProfileStringW(L"windows", L"layoutMemory", L"0", runtime.config.c_str());
    auto disabled = smart::scene(); action(RestoreTilingLayout);
    check(same(smart::scene(), disabled) && tilememory::read(path).has_value(), "disabling neither restores nor deletes templates");
}
int wmain() {
    SuiteLock suiteLock; // one system-touching test run at a time (suite_lock.hpp)
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try {
        memoryModelTests(); memoryNativeTests();
        std::cout << memoryChecks << " layout memory checks passed on isolated desktop\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL layout memory: " << error.what() << std::endl;
        return 1;
    }
}

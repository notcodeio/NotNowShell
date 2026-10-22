// Reads a minidump (WER's %LOCALAPPDATA%\CrashDumps or Shellarchy's own %LOCALAPPDATA%\Shellarchy\crashes) without a debugger:
// exception, the Shellarchy and system modules, the modules that were already unloaded, and the faulting thread's stack
// scanned for return addresses. With `--symbols <folder>` (a build made with `./build.ps1 -DebugInfo`: exe/dll and .pdb side
// by side) every address is resolved to function and line, including addresses inside a DLL that was unloaded before the
// crash (its image is loaded again at the old base from the folder).
//   build:  zig c++ -std=c++17 -O2 -DUNICODE -D_UNICODE -target x86_64-windows-gnu dev/dumpinfo.cpp -o dumpinfo.exe -municode -ldbghelp
//           (./build.ps1 -DebugInfo does it)
//   use:    dumpinfo.exe <file.dmp> [--symbols <folder>] [--words <n>] [--modules]
// The folder must hold the build the dump came from. WER dumps only match a -DebugInfo build of the same sources.
#include <windows.h>
#include <dbghelp.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static const unsigned char* base;
struct Mod {
    uint64_t b;
    uint32_t size, ts;
    std::wstring name;
    bool unloaded;
};
static std::vector<Mod> mods;
struct Range {
    uint64_t va, size;
    const unsigned char* p;
};
static std::vector<Range> memory;
static HANDLE proc = GetCurrentProcess();
static bool haveSymbols = false;

static std::wstring text(RVA r) {
    auto s = (const MINIDUMP_STRING*)(base + r);
    return std::wstring(s->Buffer, s->Length / 2);
}
static std::wstring leaf(const std::wstring& s) {
    auto i = s.find_last_of(L"\\/");
    return i == std::wstring::npos ? s : s.substr(i + 1);
}
static const Mod* moduleOf(uint64_t a) {
    for (auto& m : mods)
        if (!m.unloaded && a >= m.b && a < m.b + m.size) return &m;
    for (auto& m : mods)
        if (m.unloaded && a >= m.b && a < m.b + m.size) return &m;
    return nullptr;
}
static const unsigned char* read(uint64_t a, size_t n) {
    for (auto& r : memory)
        if (a >= r.va && a + n <= r.va + r.size) return r.p + (a - r.va);
    return nullptr;
}
static void describe(uint64_t a) {
    auto m = moduleOf(a);
    if (!m) {
        wprintf(L"?");
        return;
    }
    wprintf(L"%s+0x%llx%s", leaf(m->name).c_str(), (unsigned long long)(a - m->b), m->unloaded ? L" (unloaded)" : L"");
    if (!haveSymbols) return;
    char buffer[sizeof(SYMBOL_INFO) + 512]{};
    auto s = (SYMBOL_INFO*)buffer;
    s->SizeOfStruct = sizeof(SYMBOL_INFO);
    s->MaxNameLen = 500;
    DWORD64 displacement = 0;
    if (!SymFromAddr(proc, a, &displacement, s)) return;
    printf(" = %s+0x%llx", s->Name, (unsigned long long)displacement);
    IMAGEHLP_LINE64 line{sizeof(line)};
    DWORD lineDisplacement = 0;
    if (SymGetLineFromAddr64(proc, a, &lineDisplacement, &line)) printf(" [%s:%lu]", line.FileName, line.LineNumber);
}
static std::string narrow(const std::wstring& w) {
    std::string s(w.size() * 3 + 1, 0);
    int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), s.data(), (int)s.size(), nullptr, nullptr);
    s.resize(n > 0 ? n : 0);
    return s;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        puts("dumpinfo <file.dmp> [--symbols <folder>] [--words <n>] [--modules]");
        return 2;
    }
    std::wstring symbols;
    int words = 1500;
    bool allModules = false;
    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--symbols" && i + 1 < argc) symbols = argv[++i];
        else if (a == L"--words" && i + 1 < argc) words = _wtoi(argv[++i]);
        else if (a == L"--modules") allModules = true;
    }
    HANDLE file = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        puts("cannot open the dump");
        return 1;
    }
    HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    base = mapping ? (const unsigned char*)MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;
    if (!base) {
        puts("cannot map the dump");
        return 1;
    }
    MINIDUMP_DIRECTORY* dir;
    PVOID stream;
    ULONG size;
    if (MiniDumpReadDumpStream((PVOID)base, ModuleListStream, &dir, &stream, &size)) {
        auto l = (MINIDUMP_MODULE_LIST*)stream;
        for (ULONG i = 0; i < l->NumberOfModules; i++) {
            auto& x = l->Modules[i];
            mods.push_back({x.BaseOfImage, x.SizeOfImage, x.TimeDateStamp, text(x.ModuleNameRva), false});
        }
    }
    if (MiniDumpReadDumpStream((PVOID)base, UnloadedModuleListStream, &dir, &stream, &size)) {
        auto h = (MINIDUMP_UNLOADED_MODULE_LIST*)stream;
        auto u = (const MINIDUMP_UNLOADED_MODULE*)((const unsigned char*)stream + h->SizeOfHeader);
        for (ULONG i = 0; i < h->NumberOfEntries; i++, u = (const MINIDUMP_UNLOADED_MODULE*)((const unsigned char*)u + h->SizeOfEntry)) {
            bool seen = false;
            for (auto& m : mods) seen |= m.unloaded && m.b == u->BaseOfImage && leaf(m.name) == leaf(text(u->ModuleNameRva));
            if (!seen) mods.push_back({u->BaseOfImage, u->SizeOfImage, u->TimeDateStamp, text(u->ModuleNameRva), true});
        }
    }
    if (MiniDumpReadDumpStream((PVOID)base, Memory64ListStream, &dir, &stream, &size)) {
        auto l = (MINIDUMP_MEMORY64_LIST*)stream;
        auto d = (MINIDUMP_MEMORY_DESCRIPTOR64*)(l + 1);
        uint64_t offset = l->BaseRva;
        for (ULONG64 i = 0; i < l->NumberOfMemoryRanges; i++) {
            memory.push_back({d[i].StartOfMemoryRange, d[i].DataSize, base + offset});
            offset += d[i].DataSize;
        }
    }
    if (MiniDumpReadDumpStream((PVOID)base, MemoryListStream, &dir, &stream, &size)) {
        auto l = (MINIDUMP_MEMORY_LIST*)stream;
        for (ULONG i = 0; i < l->NumberOfMemoryRanges; i++) {
            auto& r = l->MemoryRanges[i];
            memory.push_back({r.StartOfMemoryRange, r.Memory.DataSize, base + r.Memory.Rva});
        }
    }
    if (MiniDumpReadDumpStream((PVOID)base, MiscInfoStream, &dir, &stream, &size)) {
        auto mi = (MINIDUMP_MISC_INFO*)stream;
        if (mi->Flags1 & MINIDUMP_MISC1_PROCESS_ID) printf("pid %u\n", (unsigned)mi->ProcessId);
    }
    if (!symbols.empty()) {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_ALLOW_ABSOLUTE_SYMBOLS);
        SymInitialize(proc, narrow(symbols).c_str(), FALSE);
        for (auto& m : mods) {
            auto path = symbols + L"\\" + leaf(m.name);
            if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            if (SymLoadModuleEx(proc, nullptr, narrow(path).c_str(), nullptr, m.b, m.size, nullptr, 0)) haveSymbols = true;
        }
        if (!haveSymbols) puts("no module of the dump was found in the symbols folder");
    }
    if (!MiniDumpReadDumpStream((PVOID)base, ExceptionStream, &dir, &stream, &size)) {
        puts("no exception stream: not a crash dump");
        return 2;
    }
    auto e = (MINIDUMP_EXCEPTION_STREAM*)stream;
    auto& er = e->ExceptionRecord;
    printf("exception 0x%08x thread %u address 0x%llx\n", (unsigned)er.ExceptionCode, (unsigned)e->ThreadId, (unsigned long long)er.ExceptionAddress);
    if (er.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er.NumberParameters >= 2)
        printf("  access violation: %s 0x%llx\n", er.ExceptionInformation[0] == 8 ? "executes" : er.ExceptionInformation[0] ? "writes" : "reads",
               (unsigned long long)er.ExceptionInformation[1]);
    wprintf(L"  at ");
    describe(er.ExceptionAddress);
    wprintf(L"\n");
    auto c = (const CONTEXT*)(base + e->ThreadContext.Rva);
    printf("RIP %llx RSP %llx RBP %llx RAX %llx RBX %llx RCX %llx RDX %llx RSI %llx RDI %llx\n", (unsigned long long)c->Rip, (unsigned long long)c->Rsp,
           (unsigned long long)c->Rbp, (unsigned long long)c->Rax, (unsigned long long)c->Rbx, (unsigned long long)c->Rcx, (unsigned long long)c->Rdx,
           (unsigned long long)c->Rsi, (unsigned long long)c->Rdi);
    wprintf(L"RIP: ");
    describe(c->Rip);
    wprintf(L"\n");
    printf("code at RIP:");
    if (auto p = read(c->Rip, 16)) for (int i = 0; i < 16; i++) printf(" %02x", p[i]);
    else printf(" (not in the dump)");
    printf("\nmodules:\n");
    for (auto& m : mods) {
        auto n = leaf(m.name);
        bool ours = n.find(L"Shellarchy") != std::wstring::npos || n.find(L"AetherUI") != std::wstring::npos || n == L"windows.dll" || n == L"panel.dll" || n == L"launcher.dll" || n == L"tray.dll";
        if (ours || allModules) wprintf(L"  %016llx %8x ts %08x %s%s\n", (unsigned long long)m.b, m.size, m.ts, n.c_str(), m.unloaded ? L"  (unloaded)" : L"");
    }
    printf("stack of the faulting thread (return-address candidates):\n");
    uint64_t sp = c->Rsp;
    for (int i = 0; i < words; i++) {
        auto p = read(sp + (uint64_t)i * 8, 8);
        if (!p) {
            if (i == 0) puts("  the stack is not in the dump");
            break;
        }
        uint64_t v = *(const uint64_t*)p;
        if (moduleOf(v)) {
            wprintf(L"  [rsp+%x] %016llx ", i * 8, (unsigned long long)v);
            describe(v);
            wprintf(L"\n");
        }
    }
    return 0;
}

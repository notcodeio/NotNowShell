// By hand: `pdf-probe.exe file.pdf [page]` renders one page through src/pdf_render.hpp and prints what happened at each step.
#include "../src/pdf_render.hpp"
#include <cstdio>
int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    freopen("pdf-probe.log", "w", stdout);
    pdfrender::Document doc;
    ULONGLONG t0 = GetTickCount64();
    bool opened = pdfrender::open(argv[1], doc);
    wprintf(L"open: %d pages %u (%llu ms)\n", opened, doc.pages, GetTickCount64() - t0);
    if (!opened) return 1;
    std::vector<uint32_t> pixels;
    int w = 0, h = 0;
    t0 = GetTickCount64();
    UINT32 page = argc > 2 ? (UINT32)_wtoi(argv[2]) : 0;
    bool ok = pdfrender::render(doc, page, 1700, pixels, w, h);
    wprintf(L"render page %u: %d %d x %d (%llu ms)\n", page, ok, w, h, GetTickCount64() - t0);
    fflush(stdout);
    return ok ? 0 : 1;
}

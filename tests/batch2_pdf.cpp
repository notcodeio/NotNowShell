#include "../src/pdf_render.hpp"
#include "batch2_deadline.hpp"
#include <cmath>
static int rasterCalls = 0;
static float pageWidth = 10000000.f, pageHeight = 10000000.f;
static ULONG STDMETHODCALLTYPE releaseFake(void*) { return 1; }
static HRESULT STDMETHODCALLTYPE getSize(void*, void* result) {
    float size[] = {pageWidth, pageHeight};
    memcpy(result, size, sizeof(size));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE raster(void*, void*, void**) { ++rasterCalls; return E_FAIL; }
static HRESULT STDMETHODCALLTYPE rasterOptions(void*, void*, void*, void**) { ++rasterCalls; return E_FAIL; }
static void* pageSlots[14]{};
static void** pageTable = pageSlots;
static HRESULT STDMETHODCALLTYPE getPage(void*, UINT32, void** out) { *out = &pageTable; return S_OK; }
static void* documentSlots[9]{};
static void** documentTable = documentSlots;
static std::string makePdf(int width, int height) {
    std::string text = "%PDF-1.4\n", content = "0 0 1 rg 10 10 40 40 re f\n";
    std::vector<std::string> objects = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + std::to_string(width) + " " + std::to_string(height) +
            "] /Resources << >> /Contents 4 0 R >>",
        "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream"};
    std::vector<size_t> offsets;
    for (size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(text.size());
        text += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    size_t xref = text.size();
    text += "xref\n0 5\n0000000000 65535 f \n";
    for (auto offset : offsets) { char row[32]; snprintf(row, sizeof(row), "%010zu 00000 n \n", offset); text += row; }
    text += "trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    return text;
}
static bool writePdf(const std::wstring& path, const std::string& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(file, bytes.data(), (DWORD)bytes.size(), &wrote, nullptr) && wrote == bytes.size();
    CloseHandle(file);
    return ok;
}
static bool unchanged(const std::wstring& path, const std::string& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    std::string result(bytes.size() + 1, '\0');
    DWORD got = 0;
    bool ok = ReadFile(file, result.data(), (DWORD)result.size(), &got, nullptr);
    CloseHandle(file);
    result.resize(got);
    return ok && result == bytes;
}
int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc == 1) {
        auto child = batch2Child(L"--preflight");
        printf("PDF preflight child: exit=%lu elapsed=%llu ms peak=%zu bytes\n", child.code, child.elapsed, child.peakBytes);
        bool ok = child.exited && child.code == 0 && child.peakBytes <= (256u << 20);
#ifdef SHELLARCHY_PDF_BUDGETS
        wchar_t temp[MAX_PATH]{}, file[MAX_PATH]{};
        GetTempPathW(MAX_PATH, temp);
        GetTempFileNameW(temp, L"SP2", 0, file);
        for (bool huge : {false, true}) {
            auto bytes = makePdf(huge ? 10000 : 300, huge ? 10000 : 400);
            auto path = std::wstring(file) + (huge ? L"-huge.pdf" : L"-ordinary.pdf");
            if (!writePdf(path, bytes)) return 2;
            auto real = batch2Child(std::wstring(huge ? L"--huge \"" : L"--real \"") + path + L"\"");
            bool intact = unchanged(path, bytes);
            printf("PDF %s: exit=%lu elapsed=%llu ms peak=%zu bytes unchanged=%d\n", huge ? "huge" : "ordinary",
                   real.code, real.elapsed, real.peakBytes, intact);
            ok = ok && real.exited && real.code == 0 && real.peakBytes <= (256u << 20) && intact;
            DeleteFileW(path.c_str());
        }
        DeleteFileW(file);
#endif
        return ok ? 0 : 1;
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (argc > 2) {
        pdfrender::Document doc;
        bool opened = pdfrender::open(argv[2], doc);
        std::vector<uint32_t> pixels;
        int width = 0, height = 0;
        bool rendered = opened && pdfrender::render(doc, 0, 512, pixels, width, height);
        bool huge = !wcscmp(argv[1], L"--huge");
        printf("real PDF: opened=%d rendered=%d %dx%d\n", opened, rendered, width, height);
        return opened && (huge ? !rendered : rendered && width > 0 && height > 0 && width <= 512 && height <= 512) ? 0 : 1;
    }
    pageSlots[2] = (void*)releaseFake;
    pageSlots[6] = (void*)raster;
    pageSlots[7] = (void*)rasterOptions;
    pageSlots[10] = (void*)getSize;
    documentSlots[2] = (void*)releaseFake;
    documentSlots[6] = (void*)getPage;
    pdfrender::Document doc;
    doc.object = &documentTable;
    doc.pages = 1;
    std::vector<uint32_t> pixels;
    int width = 0, height = 0;
    pdfrender::render(doc, 0, 1700, pixels, width, height);
    int checks = 1, failed = rasterCalls != 0;
    if (failed) printf("FAIL huge PDF rejected before rasterization\n");
#ifdef SHELLARCHY_PDF_BUDGETS
    pdfrender::Limits tiny;
    tiny.memoryBytes = 16;
    pageWidth = 600;
    pageHeight = 800;
    rasterCalls = 0;
    pdfrender::render(doc, 0, 1700, pixels, width, height, tiny);
    ++checks;
    if (rasterCalls != 0) { ++failed; printf("FAIL artificial PDF memory budget is enforced before rasterization\n"); }
    UINT w = 0, h = 0;
    for (float value : {0.f, -1.f, INFINITY, NAN}) {
        ++checks;
        if (pdfrender::plan(value, 800, 1700, w, h)) { ++failed; printf("FAIL invalid PDF dimensions rejected\n"); }
    }
    ++checks;
    if (!pdfrender::plan(600, 800, 400, w, h) || w != 300 || h != 400) { ++failed; printf("FAIL ordinary PDF keeps aspect ratio\n"); }
#endif
    printf("%d/%d batch2 PDF checks passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}

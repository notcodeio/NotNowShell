// qpdf side of Shellarchy Actions (see actions_pdfops.hpp). Compiled as C++20 into a static library by build.ps1.
#include "actions_pdfops.hpp"
#include <windows.h>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <qpdf/QPDFWriter.hh>
#include <qpdf/QPDFExc.hh>
namespace pdfops {
struct Doc {
    QPDF qpdf;
    std::vector<QPDFPageObjectHelper> pages;
};
static std::string utf8(const std::wstring& text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), n, nullptr, nullptr);
    return out;
}
std::shared_ptr<Doc> open(const std::wstring& path, Error& error) {
    error = Error::None;
    try {
        auto doc = std::make_shared<Doc>();
        doc->qpdf.setSuppressWarnings(true);
        doc->qpdf.processFile(utf8(path).c_str());
        if (doc->qpdf.isEncrypted()) { error = Error::Encrypted; return nullptr; }
        doc->pages = QPDFPageDocumentHelper(doc->qpdf).getAllPages();
        return doc;
    } catch (const QPDFExc& e) {
        error = e.getErrorCode() == qpdf_e_password ? Error::Encrypted : Error::Damaged;
    } catch (const std::exception&) {
        error = Error::Open;
    }
    return nullptr;
}
int pageCount(const Doc& doc) { return (int)doc.pages.size(); }
Error save(const std::vector<std::pair<const Doc*, int>>& pages, FILE* out) {
    try {
        QPDF target;
        target.emptyPDF();
        QPDFPageDocumentHelper helper(target);
        for (auto [doc, number] : pages) {
            if (!doc || number < 1 || number > (int)doc->pages.size()) return Error::Damaged;
            helper.addPage(doc->pages[number - 1], false); // a foreign page is copied with everything it needs
        }
        QPDFWriter writer(target);
        writer.setOutputFile("Shellarchy", out, false);
        writer.setCompressStreams(true);
        writer.setObjectStreamMode(qpdf_o_disable); // plain objects: readable by any tool, and our pages hold no object-stream-worthy structure
        writer.write();
        return fflush(out) == 0 ? Error::None : Error::Write;
    } catch (const QPDFExc&) {
        return Error::Damaged;
    } catch (const std::exception&) {
        return Error::Write;
    }
}
} // namespace pdfops

#pragma once
// PDF page operations of Shellarchy Actions on top of qpdf (third_party/qpdf, Apache-2.0). qpdf needs C++20, so it is compiled apart
// (src/actions_pdfops.cpp) and only this plain interface is visible to the rest of the code. No window, no COM.
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>
namespace pdfops {
enum class Error { None, Open, Encrypted, Damaged, Write };
struct Doc;
// shortcut: a PDF with any encryption (even without a password) is refused, so protection is never stripped; upgrade if a "remove password" action is wanted.
std::shared_ptr<Doc> open(const std::wstring& path, Error& error);
int pageCount(const Doc& doc);
// One new PDF from pages of open documents (document, 1-based page); written to `out` (a binary FILE* the caller owns, flushed here).
Error save(const std::vector<std::pair<const Doc*, int>>& pages, FILE* out);
} // namespace pdfops

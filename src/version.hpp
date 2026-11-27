#pragma once
// Product version shown in Settings > About. The release workflow rewrites the number on the marked line (the build does not stamp dates: -Wdate-time).
namespace product {
inline constexpr wchar_t Version[] = L"1.1.0"; // x-release-please-version
// Owner, 6.11.2026: a commercial program, all rights reserved (no open-source licence; the licence terms are those of the store where it was obtained).
inline constexpr wchar_t Copyright[] = L"© 2026 NotNow";
} // namespace product

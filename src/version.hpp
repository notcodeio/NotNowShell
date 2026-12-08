#pragma once
// Product version shown in Settings > About. The release workflow rewrites the number on the marked line (the build does not stamp dates: -Wdate-time).
namespace product {
inline constexpr wchar_t Version[] = L"1.4.0"; // x-release-please-version
// Public release under MIT (LICENSE.txt); version 0.0.1 = first open-source GitHub release (semver MAJOR.MINOR.PATCH).
inline constexpr wchar_t Copyright[] = L"© 2026 NotNow";
} // namespace product

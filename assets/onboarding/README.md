# Guide assets

The guide window (`ShellarchyOnboarding.exe`, `src/onboarding.cpp`) draws its pictures itself from the theme's colours
(`src/onboarding_art.hpp`), so no image or video files are shipped for now. Real clips (6-10 s, silent, looped) are made later by
recording the live shell on a separate test stand, never the owner's screen; they are not in this folder yet.

- `whatsnew.txt`: the text of the "What's new" page (English and Russian, one file, format described at its top).
  The build and the packaging scripts copy this folder next to the exe as `onboarding\`.

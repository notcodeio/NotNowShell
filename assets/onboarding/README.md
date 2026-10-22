# Local learning media

Original Shellarchy teaching scenes, authored from `src/onboarding_scene.hpp` and `onboarding_model.hpp`.
They depict the interactive teaching desktop, not the user's real applications or a captured Windows session.

- Four silent MP4 clips per language (launcher, tiling, floating, workspaces), 960×480 / 24 fps / six seconds.
- Eight PNG posters per language, including static appearance and recovery examples.
- Frames are rendered by the native Shellarchy helper through Direct2D/WIC; videos encoded by authoring-only ffmpeg/libx264.
- No third-party wallpaper, stock footage, user document, application recording, runtime encoder or font binary is included.
- Text uses the Windows-installed Segoe UI font at authoring time. Fonts themselves are not redistributed.

Regenerate with `dev/build-onboarding-media.ps1`. Runtime playback is local and optional; the Practice renderer remains usable without media services.

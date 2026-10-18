#pragma once
namespace tiletree {
enum class Route { Keep, AdoptActual, ReturnPreferred };
inline Route route(bool connected, bool matches, bool dragging, bool fullscreen, bool pending, bool reconnected) {
    if (!connected || matches || dragging || fullscreen) return Route::Keep;
    return pending || reconnected ? Route::ReturnPreferred : Route::AdoptActual;
}
inline bool queryMinimum(bool smart, int budget, bool initialOnly, bool unchecked, bool changedDpi) {
    return !smart || (budget > 0 && (!initialOnly || unchecked || changedDpi));
}
}

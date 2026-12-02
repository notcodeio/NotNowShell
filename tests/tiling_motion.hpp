#pragma once
// Tiling glides on real windows of the isolated test desktop (included by tests/tiling.cpp, which includes windows.cpp):
// motion=off moves at once, a glide passes through intermediate rectangles in 120..180 ms and ends exactly on the target,
// a dragged window and windows over the limit jump, a new target mid-flight continues from where the window is.
static bool sameRect(const RECT& a, const RECT& b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; }
// Runs ticks until every glide ends or `limitMs` passes; returns the elapsed milliseconds and collects the left edges seen.
static RECT shownRect(HWND window) {
    RECT ghost{};
    if (winghost::visual(window, ghost)) return ghost;
    return bounds(window);
}
static double runGlides(HWND watched, std::vector<long>& lefts, double limitMs = 800) {
    double begun = tileNowMs();
    while ((!tileGlide.empty() || winghost::busy()) && tileNowMs() - begun < limitMs) {
        Sleep(4);
        tileMotionTick();
        pump();
        lefts.push_back(shownRect(watched).left);
    }
    return tileNowMs() - begun;
}
static void runTilingMotionTests() {
    auto savedClients = clients;
    clients.clear();
    bool savedMotion = tileMotionOn;
    int savedLimit = tileMotionLimit;
    auto a = createClient();
    auto b = createClient();
    auto c = createClient();
    RECT home{200, 200, 700, 600};
    // motion=off: the window is at its target as soon as the queued move is processed, and no glide exists.
    tileMotionOn = false;
    tileMotionLimit = motion::DefaultLimit;
    check(placeTile(a, home) && !tileGlide.active((uintptr_t)a), "motion off starts no glide");
    pump();
    check(sameRect(bounds(a), home), "motion off moves the window at once");
    // motion on: a long move glides.
    tileMotionOn = true;
    RECT distant{1000, 300, 1500, 700};
    check(placeTile(a, distant) && tileGlide.active((uintptr_t)a) && tileGlide.headingTo((uintptr_t)a, motion::Edges{distant.left, distant.top, distant.right, distant.bottom}),
          "a long move starts a glide");
    pump();
    check(sameRect(bounds(a), home), "the window has not jumped when the glide starts");
    int framesBefore = tileFramesTotal;
    std::vector<long> lefts;
    double took = runGlides(a, lefts);
    int distinct = 0;
    for (size_t i = 0; i < lefts.size(); ++i)
        if (lefts[i] > home.left && lefts[i] < distant.left && (i == 0 || lefts[i] != lefts[i - 1])) ++distinct;
    check(distinct >= 3, "the window passes through intermediate positions");
    check(sameRect(bounds(a), distant) && tileGlide.empty(), "the glide ends exactly on the target");
    check(took >= 100 && took <= 700, "a glide lasts about 120..180 ms, plus the picture settling");
    check(tileFramesTotal > framesBefore, "glide frames are counted");
    check(std::is_sorted(lefts.begin(), lefts.end()), "the window moves monotonically towards the target");
    std::cout << "tile motion: glide of " << took << " ms (incl. test sleeps), " << tileLastRun.frames << " frames, " << tileLastRun.moves
              << " window moves, " << tileLastRun.averageMs() << " ms per frame (worst " << tileLastRun.worstMs << " ms)" << std::endl;
    // a new target mid-flight continues from the current position (no jump back to the start)
    check(placeTile(a, home), "glide back starts");
    Sleep(40);
    tileMotionTick();
    pump();
    long midLeft = shownRect(a).left;
    RECT other{600, 500, 1100, 900};
    check(placeTile(a, other) && tileGlide.count() == 1, "a new target replaces the running glide");
    Sleep(4);
    tileMotionTick();
    pump();
    check(std::labs(shownRect(a).left - midLeft) < 250 && shownRect(a).left != home.left, "the redirected glide continues from where the window is");
    lefts.clear();
    runGlides(a, lefts);
    check(sameRect(bounds(a), other), "the redirected glide ends on the new target");
    // a window being dragged never glides
    dragging = b;
    check(placeTile(b, distant) && !tileGlide.active((uintptr_t)b), "a dragged window is not animated");
    dragging = nullptr;
    pump();
    // the number of windows gliding at once is bounded
    tileMotionLimit = 1;
    RECT low{100, 700, 600, 1000};
    placeTile(a, home);
    pump();
    tileGlide.clear();
    winghost::dropAll();
    check(placeTile(a, distant) && tileGlide.active((uintptr_t)a), "the first window glides under limit 1");
    check(placeTile(c, distant) && !tileGlide.active((uintptr_t)c), "the second window jumps under limit 1");
    pump();
    check(sameRect(bounds(c), distant), "the window over the limit is already at its target");
    lefts.clear();
    runGlides(a, lefts);
    // small moves and motion=off while a glide runs
    tileMotionLimit = 0;
    check(placeTile(a, home) && !tileGlide.active((uintptr_t)a), "zero limit replaces the previous glide with a direct move");
    pump();
    tileMotionLimit = motion::DefaultLimit;
    check(placeTile(a, distant) && tileGlide.active((uintptr_t)a), "restoring the limit starts a new glide after a direct move");
    Sleep(40);
    tileMotionTick();
    pump();
    auto continued = shownRect(a);
    check(continued.left > home.left && continued.left < distant.left,
          "a direct move leaves no stale pending geometry that suppresses the next glide");
    lefts.clear();
    runGlides(a, lefts);
    RECT nudge = distant;
    nudge.left += 1;
    nudge.right += 1;
    check(placeTile(a, nudge) && !tileGlide.active((uintptr_t)a), "a one pixel nudge is not animated");
    pump();
    placeTile(a, home);
    tileMotionOn = false;
    tileMotionTick();
    check((tileGlide.empty() || !tileGlide.active((uintptr_t)a)) && !winghost::busy(), "switching motion off ends running glides");
    tileGlide.clear();
    winghost::dropAll();
    (void)low;
    // layout driven: the classic master layout glides when the master ratio changes, and not with motion off
    clients.erase(clients.begin() + 2); // c was only for the limit check
    for (auto w : {a, b}) {
        SetWindowPos(w, nullptr, 50, 50, 400, 300, SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(w, SW_SHOWNA);
    }
    smartTiling = ribbonTiling = groupTiling = false;
    tiling = true;
    mode = layout::Mode::Master;
    setRatio(58);
    tileMotionOn = false;
    refresh();
    pump();
    auto settled = bounds(a);
    check(tileGlide.empty() && settled.right - settled.left > 400, "the layout tiles at once with motion off");
    setRatio(30);
    refresh();
    pump();
    auto narrow = bounds(a);
    check(tileGlide.empty() && narrow.right < settled.right, "a ratio change moves windows at once with motion off");
    tileMotionOn = true;
    setRatio(58);
    refresh();
    pump();
    check(!tileGlide.empty() && sameRect(bounds(a), narrow), "a ratio change starts glides with motion on, windows have not jumped");
    if (auto* g = winghost::findGhost(a))
        check(g->plate, "size-changing layout glide uses plate instead of stretched thumbnail");
    lefts.clear();
    std::vector<long> widths;
    double begun = tileNowMs();
    while ((!tileGlide.empty() || winghost::busy()) && tileNowMs() - begun < 800) {
        Sleep(4);
        tileMotionTick();
        pump();
        auto r = shownRect(a);
        widths.push_back(r.right - r.left);
    }
    pump();
    check(sameRect(bounds(a), settled), "the layout glide ends on the layout's rectangle");
    bool grew = false;
    for (auto width : widths)
        if (width > narrow.right - narrow.left && width < settled.right - settled.left) grew = true;
    check(grew, "the layout glide resizes through intermediate sizes");
    check(tileRunsTotal >= 1, "finished glide runs are logged");
    auto enteringFullscreen = createClient();
    check(placeTile(enteringFullscreen,distant),"a window can start a glide before maximizing");
    ShowWindow(enteringFullscreen,SW_MAXIMIZE);
    tileMotionTick();pump();
    check(!tileGlide.active((uintptr_t)enteringFullscreen),"maximizing cancels an in-flight tile so old geometry cannot fight the fullscreen transition");
    clients.erase(std::remove_if(clients.begin(),clients.end(),[&](const auto& client){return client.w==enteringFullscreen;}),clients.end());
    DestroyWindow(enteringFullscreen);
    auto refusing = createClient();
    SetPropW(refusing,L"Audit.RefuseGeometry",(HANDLE)1);
    check(placeTile(refusing,distant),"a refusing native window accepts asynchronous placement requests");
    lefts.clear();
    runGlides(refusing,lefts);
    check(tileGlide.empty() && tileLastRun.moves<=2,"a refused intermediate rectangle is not queued once per frame; final target is still sent");
    RemovePropW(refusing,L"Audit.RefuseGeometry");
    DestroyWindow(refusing);
    {
        auto moving = createClient();
        SetWindowPos(moving, nullptr, 100, 100, 400, 300, SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(moving, SW_SHOWNA);
        RECT sameSizeTarget{240, 180, 640, 480};
        check(placeTile(moving, sameSizeTarget, false), "same-size glide starts cleanly");
        if (auto* g = winghost::findGhost(moving))
            check(!g->plate, "same-size move keeps live thumbnail without plate replacement");
        tileGlide.cancel((uintptr_t)moving);
        winghost::drop(moving);
        DestroyWindow(moving);
    }
    clients.clear();
    DestroyWindow(a);
    DestroyWindow(b);
    DestroyWindow(c);
    clients = savedClients;
    tileMotionOn = savedMotion;
    tileMotionLimit = savedLimit;
}

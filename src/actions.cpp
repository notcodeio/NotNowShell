#include <winsock2.h>
#include "common.hpp"
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "crash_handler.hpp"
#include "actions_model.hpp"
#include "actions_image.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
// Shellarchy Actions (ShellarchyActions.exe): actions on pictures: convert to PNG / JPEG / WebP / BMP / TIFF, compress, resize.
//   ShellarchyActions.exe [--config <ini>] [--convert <ext> | --action <id>] [--out <folder>] --list-pipe <handle>   list from an inherited pipe
//   ShellarchyActions.exe [--config <ini>] [--convert <ext> | --action <id>] <file> <file> ...                     (by hand)
// Without an action the window lists the actions that fit ALL the files; --convert starts at once, --action compress / resize opens its
// parameters (preset + "before / after" estimate from a really encoded sample). min(cores/2, 4) background-priority workers share a memory
// budget (actions_model.hpp) and pause while a game is in front ([actions] gamePause=on). Results go next to the originals, which are never
// touched. The window shows a status per file, then "Done: N converted, M failed" and "Show in folder". Esc closes it when idle.
// Test hooks: SHELLARCHY_FAKE_GAME=<path> (a game is "in front" while that file exists); the window property Shellarchy.Actions.Peak holds the
// most workers that ran at once.
static std::wstring configPath;
static const wchar_t* ActionsClass = L"Shellarchy.Actions";
enum : UINT { WM_LISTED = WM_APP + 1, WM_PROGRESS = WM_APP + 2, WM_FINISHED = WM_APP + 3, WM_ESTIMATE = WM_APP + 4 };
enum : UINT_PTR { AnimTimer = 1 };
enum Id { IdClose = 1, IdCancel, IdFolder, IdDone, IdChange, IdReset, IdStart, IdBack, IdAction = 100, IdPreset = 200 };
enum class Phase { Loading, Choose, Options, Running, Finished };
struct Job {
    std::wstring path, leaf, message, warning, output;
    actions::FileKind kind = actions::FileKind::Unknown;
    actions::JobState state = actions::JobState::Queued;
    uint64_t before = 0, after = 0;
};
// The "before / after" estimate of the Options page, posted by its thread (WM_ESTIMATE, lParam = new Estimate).
struct Estimate {
    unsigned generation = 0;
    uint64_t total = 0, sampleBefore = 0, sampleAfter = 0;
    int sampled = 0;
};
struct Hit {
    RECT box;
    int id;
};
static HWND window;
static ui::Style style;
static render::Device device;
static render::HwndTarget target;
static vsync::Pump frames;
static ui::Press press;
static int dpi = 96, hotId = 0, selection = 0, scroll = 0;
static double lastTick = 0;
static std::vector<Hit> hits;
static std::mutex lock; // guards job states while the worker runs
static std::vector<Job> jobs;
static std::vector<const actions::Action*> available;
static const actions::Action* chosen = nullptr;
static const actions::Action* autoAction = nullptr;
static std::atomic<bool> cancel{false};
static std::vector<std::thread> workers;
static std::atomic<size_t> nextJob{0};
static std::atomic<int> liveWorkers{0}, pausedWorkers{0}, peakWorkers{0};
static std::mutex budgetLock; // guards the memory budget below
static std::condition_variable budgetWake;
static uint64_t budget = 0, inUse = 0;
static int running = 0;
static Phase phase = Phase::Loading;
static bool closeWhenDone = false, cancelled = false, gamePause = true;
static actionsimage::Params params;
static int memoryMb = 0, preset = 1; // preset: index into CompressQuality / ResizeTarget
static std::wstring fakeGame;
static unsigned estimateGeneration = 0;
static std::shared_ptr<std::atomic<bool>> estimateStop;
static std::unique_ptr<Estimate> estimate; // the latest one for the current generation
static std::wstring outFolder; // empty = next to the originals; set by --out or "Change…" (not persisted)
static std::vector<std::wstring> listFromArgs;
static HANDLE listPipe = nullptr;
static int px(int n) { return MulDiv(n, dpi, 96); }
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static std::wstring estimateText();
static std::wstring statusText() {
    using actions::JobState;
    int done = 0, failed = 0, skipped = 0, stopped = 0, total = 0, finishedCount = 0;
    uint64_t before = 0, after = 0;
    {
        std::lock_guard<std::mutex> guard(lock);
        total = (int)jobs.size();
        for (const auto& j : jobs) {
            done += j.state == JobState::Done;
            failed += j.state == JobState::Failed;
            skipped += j.state == JobState::Skipped;
            stopped += j.state == JobState::Cancelled;
            finishedCount += actions::finished(j.state);
            if (j.state == JobState::Done) before += j.before, after += j.after;
        }
    }
    if (phase == Phase::Loading) return tr::pick(L"Reading the list…", L"Чтение списка…");
    if (phase == Phase::Choose) return available.empty() ? tr::pick(L"No actions for these files", L"Для этих файлов нет действий") : tr::pick(L"Choose an action", L"Выберите действие");
    if (phase == Phase::Options) return estimateText();
    if (phase == Phase::Running) {
        std::wstring text = std::to_wstring(finishedCount) + L" / " + std::to_wstring(total);
        if (pausedWorkers > 0) text += tr::pick(L"  ·  paused: a game is running", L"  ·  пауза: запущена игра");
        return text;
    }
    auto op = chosen ? chosen->op : actions::Op::Convert;
    std::wstring text = cancelled ? tr::pick(L"Cancelled", L"Отменено") : tr::pick(L"Done", L"Готово");
    text += L": " + std::to_wstring(done) +
            (op == actions::Op::Compress ? tr::pick(L" compressed, ", L" сжато, ") : op == actions::Op::Resize ? tr::pick(L" resized, ", L" изменено, ") : tr::pick(L" converted, ", L" сконвертировано, ")) +
            std::to_wstring(failed) + tr::pick(L" failed", L" с ошибкой");
    if (skipped) text += L", " + std::to_wstring(skipped) + tr::pick(L" skipped", L" пропущено");
    if (stopped) text += L", " + std::to_wstring(stopped) + tr::pick(L" cancelled", L" отменено");
    if (op == actions::Op::Compress && before > after) text += std::wstring(tr::pick(L"  ·  saved ", L"  ·  сэкономлено ")) + actions::sizeText(before - after, tr::russian());
    return text;
}
static void refreshTitle() {
    auto title = std::wstring(tr::pick(L"Shellarchy Actions", L"Shellarchy — действия")) + L" — " + statusText();
    SetWindowTextW(window, title.c_str());
}
// ---- Worker ---------------------------------------------------------------------------------------------------------------
static void setState(Job& job, actions::JobState state) {
    if (job.state == state || actions::canMove(job.state, state)) job.state = state;
}
// A fullscreen game in front: the Shellarchy core says so (its controller's property), or Windows does (Direct3D full screen).
static bool gameFront() {
    if (!fakeGame.empty()) return GetFileAttributesW(fakeGame.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (auto core = FindWindowW(L"Shellarchy.Controller", nullptr); core && GetPropW(core, GameProperty)) return true;
    QUERY_USER_NOTIFICATION_STATE state{};
    return SUCCEEDED(SHQueryUserNotificationState(&state)) && state == QUNS_RUNNING_D3D_FULL_SCREEN;
}
// shortcut: checked before each file, not inside one (a single picture takes seconds at most); check per strip if huge files need it.
static void waitWhileGame() {
    if (!gamePause || !gameFront()) return;
    ++pausedWorkers;
    PostMessageW(window, WM_PROGRESS, 0, 0);
    while (!cancel && gameFront()) Sleep(500);
    --pausedWorkers;
    PostMessageW(window, WM_PROGRESS, 0, 0);
}
static void measureBudget() {
    MEMORYSTATUSEX memory{sizeof(memory)};
    GlobalMemoryStatusEx(&memory);
    std::lock_guard<std::mutex> guard(budgetLock);
    budget = actions::budgetBytes(memory.ullAvailPhys, memoryMb);
}
static void stopEstimate() {
    if (!estimateStop) return;
    *estimateStop = true;
    { std::lock_guard<std::mutex> guard(budgetLock); } // an estimate waiting for the budget sees the stop after this
    budgetWake.notify_all();
}
static void releaseBudget(uint64_t held) {
    if (!held) return;
    {
        std::lock_guard<std::mutex> guard(budgetLock);
        inUse -= held;
        --running;
    }
    budgetWake.notify_all();
}
static void workerMain() {
    using actions::JobState;
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // low CPU and I/O priority: a running game does not suffer
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    for (size_t i; (i = nextJob++) < jobs.size();) { // `jobs` keeps its size during a run; its fields are under `lock`
        waitWhileGame();
        std::wstring path;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (cancel) {
                setState(jobs[i], JobState::Cancelled);
                continue;
            }
            setState(jobs[i], JobState::Running);
            path = jobs[i].path;
        }
        PostMessageW(window, WM_PROGRESS, 0, 0);
        uint64_t held = 0;
        auto reserve = [&held](uint64_t want) {
            std::unique_lock<std::mutex> guard(budgetLock);
            budgetWake.wait(guard, [want] { return cancel || actions::admit(inUse, want, budget, running); });
            if (cancel) return false;
            inUse += want;
            held = want;
            int now = ++running;
            for (int peak = peakWorkers; now > peak && !peakWorkers.compare_exchange_weak(peak, now);) {}
            return true;
        };
        auto result = actionsimage::process(path, params, cancel, outFolder, reserve);
        releaseBudget(held);
        {
            std::lock_guard<std::mutex> guard(lock);
            auto& job = jobs[i];
            if (result.cancelled) setState(job, JobState::Cancelled);
            else if (result.skipped) { job.message = result.error; setState(job, JobState::Skipped); }
            else if (result.ok) {
                job.output = result.output;
                job.warning = result.warning;
                job.before = result.before;
                job.after = result.after;
                setState(job, JobState::Done);
            } else { job.message = result.error; setState(job, JobState::Failed); }
        }
        PostMessageW(window, WM_PROGRESS, 0, 0);
    }
    if (com) CoUninitialize();
    if (--liveWorkers == 0) PostMessageW(window, WM_FINISHED, 0, 0);
}
static void joinWorkers() {
    for (auto& t : workers)
        if (t.joinable()) t.join();
    workers.clear();
}
static void startRun(const actions::Action* action) {
    if (phase == Phase::Running || !action) return;
    stopEstimate();
    chosen = action;
    params.action = action;
    if (action->op == actions::Op::Compress) params.compressQuality = actions::CompressQuality[std::clamp(preset, 0, 2)];
    if (action->op == actions::Op::Resize) params.resizeTarget = actions::ResizeTarget[std::clamp(preset, 0, 3)];
    cancel = false;
    cancelled = false;
    phase = Phase::Running;
    scroll = 0;
    measureBudget();
    nextJob = 0;
    peakWorkers = 0;
    int count = actions::workerCount(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS), jobs.size());
    liveWorkers = count;
    for (int i = 0; i < count; ++i) try {
            workers.emplace_back(workerMain);
        } catch (...) {
            if (--liveWorkers == 0) PostMessageW(window, WM_FINISHED, 0, 0); // the threads that did start finish the list
        }
    refreshTitle();
    InvalidateRect(window, nullptr, FALSE);
}
static void requestCancel() {
    if (phase != Phase::Running) return;
    cancel = true;
    cancelled = true;
    { std::lock_guard<std::mutex> guard(budgetLock); } // a worker waiting for the budget sees `cancel` after this
    budgetWake.notify_all();
    std::lock_guard<std::mutex> guard(lock);
    for (auto& j : jobs)
        if (j.state == actions::JobState::Running) setState(j, actions::JobState::Cancelling);
}
// ---- The estimate of the Options page ------------------------------------------------------------------------------------------
// A detached thread: it owns its copies, takes the shared memory budget like a worker (a 100 Mp sample and the run do not overlap) and
// posts the result. wWinMain waits for running estimates before the process ends.
static std::atomic<int> estimatesAlive{0};
static void startEstimate() {
    stopEstimate();
    estimate.reset();
    if (!chosen) return;
    auto stop = std::make_shared<std::atomic<bool>>(false);
    estimateStop = stop;
    unsigned generation = ++estimateGeneration;
    std::vector<std::wstring> paths;
    for (const auto& j : jobs) paths.push_back(j.path);
    auto action = std::make_shared<actions::Action>(*chosen); // the thread may outlive the registry at exit
    auto p = params;
    if (chosen->op == actions::Op::Compress) p.compressQuality = actions::CompressQuality[std::clamp(preset, 0, 2)];
    if (chosen->op == actions::Op::Resize) p.resizeTarget = actions::ResizeTarget[std::clamp(preset, 0, 3)];
    HWND owner = window;
    measureBudget();
    ++estimatesAlive;
    try {
        std::thread([=] {
            SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
            bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
            auto result = std::make_unique<Estimate>();
            result->generation = generation;
            for (const auto& path : paths) {
                WIN32_FILE_ATTRIBUTE_DATA data{};
                if (GetFileAttributesExW(actionsimage::longPath(path).c_str(), GetFileExInfoStandard, &data)) result->total += (uint64_t)data.nFileSizeHigh << 32 | data.nFileSizeLow;
            }
            auto local = p;
            local.action = action.get();
            for (size_t i = 0; i < paths.size() && result->sampled < 3 && !*stop; ++i) { // shortcut: the first 3 files stand for all
                actionsimage::Encoded encoded;
                uint64_t held = 0;
                auto reserve = [&](uint64_t want) {
                    std::unique_lock<std::mutex> guard(budgetLock);
                    budgetWake.wait(guard, [&] { return *stop || actions::admit(inUse, want, budget, running); });
                    if (*stop) return false;
                    inUse += want;
                    ++running;
                    held = want;
                    return true;
                };
                auto r = actionsimage::encode(paths[i], local, *stop, reserve, encoded);
                releaseBudget(held);
                if (!r.ok && !r.skipped) continue;
                result->sampleBefore += encoded.sourceBytes;
                result->sampleAfter += r.ok ? encoded.bytes.size() : encoded.sourceBytes; // a skipped file stays as it is
                ++result->sampled;
            }
            if (com) CoUninitialize();
            if (!*stop && PostMessageW(owner, WM_ESTIMATE, 0, (LPARAM)result.get())) result.release();
            --estimatesAlive;
        }).detach();
    } catch (...) { --estimatesAlive; }
}
static void openOptions(const actions::Action* action) {
    chosen = action;
    preset = 1;
    phase = Phase::Options;
    startEstimate();
}
// Opens Explorer on the last result (or the first file). A thread: starting a process must not stall the window.
static void showInFolder() {
    std::wstring path;
    {
        std::lock_guard<std::mutex> guard(lock);
        for (const auto& j : jobs)
            if (!j.output.empty()) path = j.output;
        if (path.empty() && !jobs.empty()) path = jobs.front().path;
    }
    if (path.empty()) return;
    try {
        std::thread([path] {
            wchar_t self[32768]{};
            GetModuleFileNameW(nullptr, self, 32768);
            std::wstring files = self;
            files.resize(files.find_last_of(L"\\/") + 1);
            files += L"ShellarchyFiles.exe";
            std::wstring exe, line;
            if (GetFileAttributesW(files.c_str()) != INVALID_FILE_ATTRIBUTES) {
                // Shellarchy Files opens the folder of the result; no trailing backslash before the closing quote
                std::wstring folder = path.substr(0, path.find_last_of(L"\\/"));
                if (folder.size() == 2 && folder[1] == L':') folder += L'\\';
                exe = files;
                line = L"\"" + files + L"\" --config \"" + configPath + L"\" \"" + folder + L"\"";
                if (folder.back() == L'\\') line.insert(line.size() - 1, L"\\"); // "D:\" + quote would escape the quote: double it
            } else {
                wchar_t system[MAX_PATH]{};
                GetWindowsDirectoryW(system, MAX_PATH);
                exe = std::wstring(system) + L"\\explorer.exe";
                line = L"\"" + exe + L"\" /select,\"" + path + L"\"";
            }
            STARTUPINFOW si{sizeof(si)};
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        }).detach();
    } catch (...) {}
}
// Folder picker, modal on our own UI thread (our process only).
static void pickFolder() {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (SUCCEEDED(dialog->Show(window))) {
        IShellItem* item = nullptr;
        PWSTR name = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
            outFolder = name;
            CoTaskMemFree(name);
        }
        if (item) item->Release();
    }
    dialog->Release();
}
static int presetCount() { return chosen && chosen->op == actions::Op::Resize ? 4 : 3; }
// A row of the action list: Convert starts at once, Compress and Resize open their parameters.
static void choose(const actions::Action* action) {
    if (action->op == actions::Op::Convert) startRun(action);
    else openOptions(action);
}
static void activate(int id) {
    bool settings = phase == Phase::Choose || phase == Phase::Options;
    if (id == IdChange && settings) pickFolder();
    else if (id == IdReset && settings) outFolder.clear();
    else if (id == IdClose || id == IdDone) PostMessageW(window, WM_CLOSE, 0, 0);
    else if (id == IdCancel) requestCancel();
    else if (id == IdFolder) showInFolder();
    else if (id == IdStart && phase == Phase::Options) startRun(chosen);
    else if (id == IdBack && phase == Phase::Options) {
        stopEstimate();
        phase = Phase::Choose;
    } else if (id >= IdPreset && id < IdPreset + presetCount() && phase == Phase::Options && preset != id - IdPreset) {
        preset = id - IdPreset;
        startEstimate();
    } else if (id >= IdAction && id < IdPreset && phase == Phase::Choose && id - IdAction < (int)available.size()) choose(available[id - IdAction]);
    refreshTitle();
    InvalidateRect(window, nullptr, FALSE);
}
// ---- Loading the list (thread) ------------------------------------------------------------------------------------------------
static void loaderMain() {
    std::vector<std::wstring> paths = listFromArgs;
    if (listPipe) {
        std::string bytes;
        char buffer[1 << 15];
        DWORD got = 0;
        while (ReadFile(listPipe, buffer, sizeof(buffer), &got, nullptr) && got) bytes.append(buffer, got);
        CloseHandle(listPipe);
        listPipe = nullptr;
        std::wstring blob((const wchar_t*)bytes.data(), bytes.size() / sizeof(wchar_t));
        for (auto& p : actions::splitList(blob)) paths.push_back(p);
    }
    std::vector<Job> loaded;
    for (const auto& p : paths) {
        Job job;
        job.path = p;
        job.leaf = actions::leafOf(p);
        job.kind = actionsimage::sniff(p);
        if (job.kind == actions::FileKind::Unknown) job.kind = actions::kindFromExtension(p); // a damaged picture stays a picture and fails visibly
        loaded.push_back(std::move(job));
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        jobs = std::move(loaded);
    }
    PostMessageW(window, WM_LISTED, 0, 0);
}
// ---- Drawing --------------------------------------------------------------------------------------------------------------------
static void drawButton(const ui::Canvas& c, RECT box, int id, const std::wstring& caption, ui::Kind kind) {
    hits.push_back({box, id});
    ui::State state;
    state.hot = hotId == id ? 1.f : 0.f;
    state.pressed = press.of(id);
    ui::button(c, render::rect(box), caption, kind, state);
}
static std::wstring presetLabel(int i) {
    if (chosen && chosen->op == actions::Op::Resize) {
        int target = actions::ResizeTarget[i];
        return target < 0 ? std::to_wstring(-target) + L"%" : std::to_wstring(target) + L" px";
    }
    const wchar_t* names[3][2] = {{L"High quality", L"Высокое качество"}, {L"Balanced", L"Баланс"}, {L"Smallest", L"Сильное сжатие"}};
    return tr::pick(names[i][0], names[i][1]);
}
static std::wstring runningText() {
    if (chosen->op == actions::Op::Compress) return tr::pick(L"Compressing", L"Сжатие");
    if (chosen->op == actions::Op::Resize) return std::wstring(tr::pick(L"Resizing to ", L"Размер: ")) + presetLabel(std::clamp(preset, 0, 3));
    return std::wstring(tr::pick(L"Converting to ", L"Конвертация в ")) + (chosen->en + 11); // "Convert to PNG" -> "PNG"
}
// "Before 24.1 MB → after ≈ 6.3 MB (−74%)"
static std::wstring estimateText() {
    if (!estimate) return tr::pick(L"Estimating the result size…", L"Оценка размера результата…");
    bool ru = tr::russian();
    if (!estimate->sampled) return tr::pick(L"Cannot estimate: no file could be read", L"Оценить не удалось: файлы не читаются");
    uint64_t after = actions::estimateTotal(estimate->sampleBefore, estimate->sampleAfter, estimate->total);
    std::wstring text = std::wstring(tr::pick(L"Before ", L"Было ")) + actions::sizeText(estimate->total, ru) + tr::pick(L"  →  after ", L"  →  станет ") +
                        (estimate->sampled < (int)jobs.size() ? L"≈ " : L"") + actions::sizeText(after, ru);
    if (estimate->total && after < estimate->total) text += L"  (−" + std::to_wstring((int)((estimate->total - after) * 100 / estimate->total)) + L"%)";
    return text;
}
static void draw() {
    using actions::JobState;
    RECT r;
    GetClientRect(window, &r);
    auto rt = target.begin(device, window);
    if (!rt) return;
    ui::Canvas c{rt, device.write, style};
    rt->Clear(render::color(style.bg));
    ui::card(c, render::rect(r));
    hits.clear();
    const int pad = px(20), headerH = px(68), footerH = px(64);
    bool listed = phase != Phase::Loading, images = true; // the loader thread owns `jobs` until WM_LISTED
    if (listed)
        for (const auto& j : jobs) images = images && actions::readable(j.kind);
    RECT title{pad, px(12), r.right - px(64), px(40)};
    c.text(!listed || jobs.empty() ? tr::pick(L"Actions", L"Действия") : actions::countText(jobs.size(), images, tr::russian()), title, ui::font::Heading + 2, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg());
    RECT sub{pad, px(40), r.right - px(64), px(60)};
    std::wstring subtitle = statusText();
    if (phase == Phase::Running && chosen) subtitle = runningText() + L"  ·  " + subtitle;
    if (phase == Phase::Options && chosen) { subtitle = tr::pick(chosen->en, chosen->ru); if (!subtitle.empty() && subtitle.back() == L'…') subtitle.pop_back(); }
    c.text(subtitle, sub, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, phase == Phase::Finished ? c.accent() : c.fg(ui::alpha::Hint));
    RECT closeBox{r.right - px(48), px(14), r.right - px(16), px(46)};
    hits.push_back({closeBox, IdClose});
    float closeHot = hotId == IdClose ? 1.f : 0.f;
    if (closeHot > 0) c.fill(render::rect(closeBox), ui::radius::Button, c.fg(ui::alpha::Hover));
    c.text(L"×", closeBox, 20, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.85f), DWRITE_TEXT_ALIGNMENT_CENTER);
    ui::divider(c, (float)pad, (float)(r.right - pad), (float)headerH - 1);
    RECT body{pad, headerH + px(8), r.right - pad, r.bottom - footerH};
    auto saveRow = [&] { // "Save to: …  [Reset] [Change…]"
        int saveH = px(36), bw = px(92), rw = px(76);
        int textRight = body.right - bw - px(8) - (outFolder.empty() ? 0 : rw + px(8));
        std::wstring where = outFolder.empty() ? std::wstring(tr::pick(L"Next to originals", L"Рядом с оригиналами")) : (actions::leafOf(outFolder).empty() ? outFolder : actions::leafOf(outFolder));
        c.text(std::wstring(tr::pick(L"Save to: ", L"Сохранить в: ")) + where, RECT{body.left, body.top, textRight, body.top + saveH - px(4)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.85f));
        drawButton(c, RECT{body.right - bw, body.top, body.right, body.top + saveH - px(4)}, IdChange, tr::pick(L"Change…", L"Изменить…"), ui::Kind::Normal);
        if (!outFolder.empty()) drawButton(c, RECT{body.right - bw - px(8) - rw, body.top, body.right - bw - px(8), body.top + saveH - px(4)}, IdReset, tr::pick(L"Reset", L"Сбросить"), ui::Kind::Normal);
        body.top += saveH;
    };
    if (phase == Phase::Options) {
        saveRow();
        body.top += px(8);
        int n = presetCount(), gap = px(8), bh = px(38), bw = (body.right - body.left - gap * (n - 1)) / n;
        for (int i = 0; i < n; ++i) {
            RECT box{body.left + i * (bw + gap), body.top, body.left + i * (bw + gap) + bw, body.top + bh};
            drawButton(c, box, IdPreset + i, presetLabel(i), i == preset ? ui::Kind::Primary : ui::Kind::Normal);
        }
        body.top += bh + px(16);
        c.text(estimateText(), RECT{body.left, body.top, body.right, body.top + px(26)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, c.fg(.95f));
        body.top += px(34);
        std::wstring hint = chosen->op == actions::Op::Compress
                                ? tr::pick(L"JPEG loses a little quality, PNG is re-packed without loss. A file that would not get smaller is left as it is. The result is saved as “name-min”.",
                                           L"JPEG теряет немного качества, PNG пережимается без потерь. Если файл не станет меньше, он останется как есть. Результат сохраняется как «имя-min».")
                                : tr::pick(L"By the long side, the proportions are kept. Smaller pictures are not enlarged. The result is saved as “",
                                           L"По длинной стороне, пропорции сохраняются. Картинки меньше этого размера не увеличиваются. Результат сохраняется как «") +
                                      actions::outputStem(tr::pick(L"name", L"имя"), *chosen, actions::ResizeTarget[std::clamp(preset, 0, 3)]) + tr::pick(L"”.", L"».");
        c.paragraph(hint, RECT{body.left, body.top, body.right, body.top + px(80)}, ui::font::Caption, c.fg(ui::alpha::Hint));
    } else if (phase == Phase::Choose) {
        int rowH = px(44);
        saveRow();
        for (size_t i = 0; i < available.size(); ++i) {
            RECT row{body.left, body.top + (LONG)i * rowH, body.right, body.top + (LONG)(i + 1) * rowH - px(4)};
            if (row.bottom > body.bottom) break;
            hits.push_back({row, IdAction + (int)i});
            ui::State state;
            state.hot = hotId == IdAction + (int)i ? 1.f : 0.f;
            state.pressed = press.of(IdAction + (int)i);
            ui::row(c, render::rect(row), tr::pick(available[i]->en, available[i]->ru), available[i]->ext, nullptr, (int)i == selection, state);
        }
        if (available.empty()) {
            RECT note{body.left, body.top, body.right, body.top + px(60)};
            c.paragraph(tr::pick(L"These files have no common action yet. Actions work on PNG, JPEG, GIF, BMP and TIFF pictures.",
                                 L"Для этих файлов пока нет общего действия. Сейчас действия работают с картинками PNG, JPEG, GIF, BMP и TIFF."),
                        note, ui::font::Text, c.fg(.8f));
        }
    } else if (phase == Phase::Running || phase == Phase::Finished) {
        std::lock_guard<std::mutex> guard(lock);
        int rowH = px(46), view = body.bottom - body.top, total = (int)jobs.size() * rowH;
        if (phase == Phase::Running)
            for (size_t i = 0; i < jobs.size(); ++i)
                if (jobs[i].state == JobState::Running || jobs[i].state == JobState::Cancelling) {
                    if ((int)(i + 1) * rowH > scroll + view) scroll = (int)(i + 1) * rowH - view;
                    if ((int)i * rowH < scroll) scroll = (int)i * rowH;
                }
        scroll = std::clamp(scroll, 0, std::max(0, total - view));
        rt->PushAxisAlignedClip(render::rect(body), D2D1_ANTIALIAS_MODE_ALIASED);
        for (size_t i = 0; i < jobs.size(); ++i) {
            int top = body.top + (int)i * rowH - scroll;
            if (top + rowH < body.top || top > body.bottom) continue;
            const auto& j = jobs[i];
            RECT name{body.left + px(8), top + px(3), body.right - px(120), top + px(24)};
            RECT detail{body.left + px(8), top + px(24), body.right - px(120), top + px(42)};
            RECT status{body.right - px(116), top + px(3), body.right - px(8), top + px(42)};
            std::wstring state, line;
            D2D1_COLOR_F ink = c.fg(ui::alpha::Hint);
            switch (j.state) {
                case JobState::Queued: state = tr::pick(L"Waiting", L"В очереди"); break;
                case JobState::Running: state = tr::pick(L"Working…", L"Обработка…"); ink = c.accent(); break;
                case JobState::Cancelling: state = tr::pick(L"Cancelling…", L"Отмена…"); break;
                case JobState::Done: state = L"✓ " + std::wstring(tr::pick(L"Done", L"Готово")); ink = c.accent(); line = L"→ " + actions::leafOf(j.output);
                    if (chosen && chosen->op != actions::Op::Convert) line += L"  ·  " + actions::sizeText(j.before, tr::russian()) + L" → " + actions::sizeText(j.after, tr::russian());
                    break;
                case JobState::Failed: state = tr::pick(L"Failed", L"Ошибка"); ink = render::color(style.danger); line = j.message; break;
                case JobState::Cancelled: state = tr::pick(L"Cancelled", L"Отменено"); break;
                case JobState::Skipped: state = tr::pick(L"Skipped", L"Пропущено"); line = j.message; break;
            }
            if (!j.warning.empty()) line += (line.empty() ? L"" : L"  ·  ") + j.warning;
            c.text(j.leaf, name, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
            if (!line.empty()) c.text(line, detail, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, j.state == JobState::Failed ? render::color(style.danger, .85f) : c.fg(ui::alpha::Hint));
            c.text(state, status, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, ink, DWRITE_TEXT_ALIGNMENT_TRAILING);
        }
        rt->PopAxisAlignedClip();
    } else
        c.text(tr::pick(L"Reading the list…", L"Чтение списка…"), body, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f), DWRITE_TEXT_ALIGNMENT_CENTER);
    // footer
    ui::divider(c, (float)pad, (float)(r.right - pad), (float)(r.bottom - footerH));
    int by = r.bottom - footerH + px(14), bh = px(36);
    if (phase == Phase::Running) {
        int finishedCount = 0;
        {
            std::lock_guard<std::mutex> guard(lock);
            for (const auto& j : jobs) finishedCount += actions::finished(j.state);
        }
        float done = jobs.empty() ? 0.f : (float)finishedCount / (float)jobs.size();
        float cy = (float)(by + bh / 2), left = (float)pad, right = (float)(r.right - pad - px(120));
        auto track = D2D1::RectF(left, cy - 3 * style.s, right, cy + 3 * style.s);
        c.fill(track, 3, c.fg(.16f));
        if (done > 0) c.fill(D2D1::RectF(track.left, track.top, track.left + (track.right - track.left) * done, track.bottom), 3, c.accent());
        drawButton(c, RECT{r.right - pad - px(108), by, r.right - pad, by + bh}, IdCancel, tr::pick(L"Cancel", L"Отмена"), ui::Kind::Normal);
    } else if (phase == Phase::Finished) {
        drawButton(c, RECT{r.right - pad - px(100), by, r.right - pad, by + bh}, IdDone, tr::pick(L"Close", L"Закрыть"), ui::Kind::Normal);
        drawButton(c, RECT{r.right - pad - px(100) - px(12) - px(148), by, r.right - pad - px(112), by + bh}, IdFolder, tr::pick(L"Show in folder", L"Показать в папке"), ui::Kind::Primary);
    } else if (phase == Phase::Options) {
        drawButton(c, RECT{r.right - pad - px(120), by, r.right - pad, by + bh}, IdStart, tr::pick(L"Start", L"Начать"), ui::Kind::Primary);
        drawButton(c, RECT{r.right - pad - px(120) - px(12) - px(100), by, r.right - pad - px(132), by + bh}, IdBack, tr::pick(L"Back", L"Назад"), ui::Kind::Normal);
        c.text(tr::pick(L"Originals are never changed", L"Оригиналы не меняются"), RECT{pad, by, r.right - pad - px(240), by + bh}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    } else {
        c.text(tr::pick(L"Originals are never changed", L"Оригиналы не меняются"), RECT{pad, by, r.right - pad, by + bh}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    }
    target.end();
}
static int hitAt(POINT p) {
    for (const auto& h : hits)
        if (PtInRect(&h.box, p)) return h.id;
    return 0;
}
static void tick() {
    double now = vsync::nowMs();
    float dt = lastTick ? (float)std::min((now - lastTick) / 1000.0, .05) : .016f;
    lastTick = now;
    bool busy = press.step(dt, ui::reducedMotion());
    InvalidateRect(window, nullptr, FALSE);
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
static void applyScale() {
    style.init(configPath.c_str(), dpi);
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(w, &ps);
            draw();
            EndPaint(w, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (a == AnimTimer) {
                frames.ack();
                tick();
            }
            return 0;
        case WM_LISTED: {
            available.clear();
            std::vector<actions::FileKind> kinds;
            for (const auto& j : jobs) kinds.push_back(j.kind);
            available = actions::availableActions(kinds);
            phase = Phase::Choose;
            selection = 0;
            refreshTitle();
            InvalidateRect(w, nullptr, FALSE);
            // --convert runs on any picture list (a file that is not a picture fails visibly on its own); --action compress / resize opens its page
            if (autoAction) choose(autoAction);
            refreshTitle();
            return 0;
        }
        case WM_ESTIMATE: {
            std::unique_ptr<Estimate> result((Estimate*)b);
            if (phase == Phase::Options && result->generation == estimateGeneration) estimate = std::move(result);
            refreshTitle();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_PROGRESS:
            refreshTitle();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_FINISHED:
            joinWorkers();
            SetPropW(w, L"Shellarchy.Actions.Peak", (HANDLE)(INT_PTR)peakWorkers.load());
            phase = Phase::Finished;
            refreshTitle();
            InvalidateRect(w, nullptr, FALSE);
            if (closeWhenDone) DestroyWindow(w);
            return 0;
        case WM_COMMAND: // the same ids as the buttons: tests post IdCancel, IdPreset + n, IdStart
            activate(LOWORD(a));
            return 0;
        case WM_NCHITTEST: {
            LRESULT hit = DefWindowProcW(w, message, a, b);
            if (hit != HTCLIENT) return hit;
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            ScreenToClient(w, &p);
            if (p.y < px(68) && hitAt(p) == 0) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)};
            int id = hitAt(p);
            if (id != hotId) {
                hotId = id;
                InvalidateRect(w, nullptr, FALSE);
            }
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, w, 0};
            TrackMouseEvent(&track);
            return 0;
        }
        case WM_MOUSELEAVE:
            hotId = 0;
            press.up();
            wake();
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            int id = hitAt({GET_X_LPARAM(b), GET_Y_LPARAM(b)});
            if (id) {
                press.down(id);
                SetCapture(w);
                wake();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            int id = hitAt({GET_X_LPARAM(b), GET_Y_LPARAM(b)});
            bool held = press.held;
            int key = press.key;
            press.up();
            if (GetCapture() == w) ReleaseCapture();
            wake();
            if (held && id && id == key) activate(id);
            return 0;
        }
        case WM_CAPTURECHANGED: press.up(); return 0;
        case WM_MOUSEWHEEL:
            if (phase == Phase::Running || phase == Phase::Finished) {
                scroll -= GET_WHEEL_DELTA_WPARAM(a) * px(46) / WHEEL_DELTA;
                scroll = std::max(0, scroll);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE && phase != Phase::Running) DestroyWindow(w);
            else if (phase == Phase::Choose && !available.empty()) {
                if (a == VK_DOWN) selection = std::min(selection + 1, (int)available.size() - 1);
                else if (a == VK_UP) selection = std::max(selection - 1, 0);
                else if (a == VK_RETURN) choose(available[selection]);
                refreshTitle();
                InvalidateRect(w, nullptr, FALSE);
            } else if (phase == Phase::Options) {
                if (a == VK_LEFT && preset > 0) activate(IdPreset + preset - 1);
                else if (a == VK_RIGHT && preset + 1 < presetCount()) activate(IdPreset + preset + 1);
                else if (a == VK_RETURN) activate(IdStart);
            }
            return 0;
        case WM_DPICHANGED: {
            dpi = HIWORD(a);
            applyScale();
            auto suggested = (RECT*)b;
            SetWindowPos(w, nullptr, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SIZE:
            if (target.target) target.target->Resize(D2D1::SizeU(LOWORD(b), HIWORD(b)));
            return 0;
        case WM_CLOSE:
            if (phase == Phase::Running) { // cancel, then close when the worker has stopped
                closeWhenDone = true;
                requestCancel();
            } else
                DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            cancel = true;
            stopEstimate();
            { std::lock_guard<std::mutex> guard(budgetLock); }
            budgetWake.notify_all();
            joinWorkers();
            frames.stop();
            render::release(target.target);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    crash::install(L"ShellarchyActions", &configPath);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    configPath = path;
    configPath.resize(configPath.find_last_of(L"\\/"));
    configPath += L"\\shellarchy.ini";
    std::wstring convert, actionId;
    int argc = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (args) {
        for (int i = 1; i < argc; ++i) {
            if (!wcscmp(args[i], L"--config") && i + 1 < argc) configPath = args[++i];
            else if (!wcscmp(args[i], L"--convert") && i + 1 < argc) convert = args[++i];
            else if (!wcscmp(args[i], L"--action") && i + 1 < argc) actionId = args[++i];
            else if (!wcscmp(args[i], L"--out") && i + 1 < argc) outFolder = args[++i]; // the window path only; the quick menu never passes it
            else if (!wcscmp(args[i], L"--list-pipe") && i + 1 < argc) listPipe = (HANDLE)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
            else if (args[i][0] != L'-') listFromArgs.push_back(args[i]);
        }
        LocalFree(args);
    }
    if (!paths::prepareStandalone(configPath)) return 15;
    tr::setLanguage(ini(configPath.c_str(), L"ui", L"language", L"auto"));
    params.jpegQuality = number(configPath.c_str(), L"actions", L"jpegQuality", 90, 1, 100);
    params.webpQuality = number(configPath.c_str(), L"actions", L"webpQuality", 85, 1, 100);
    memoryMb = number(configPath.c_str(), L"actions", L"memoryMb", 0, 0, 1 << 20);
    gamePause = ini(configPath.c_str(), L"actions", L"gamePause", L"on") != L"off";
    if (auto fake = _wgetenv(L"SHELLARCHY_FAKE_GAME")) fakeGame = fake;
    if (!convert.empty()) autoAction = actions::convertByExtension(convert);
    if (!actionId.empty()) autoAction = actions::byId(actionId);
    target.software = true;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = ActionsClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, ActionsClass, tr::pick(L"Shellarchy Actions", L"Shellarchy — действия"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    if (!window) {
        if (SUCCEEDED(com)) CoUninitialize();
        return 1;
    }
    dpi = GetDpiForWindow(window);
    applyScale();
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(window, 33, &corner, sizeof(corner));
    COLORREF border = ui::blend(style.bg, style.fg, (int)(ui::alpha::Border * 100));
    DwmSetWindowAttribute(window, 34, &border, sizeof(border));
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &mi);
    int width = std::min<int>(px(480), (int)(mi.rcWork.right - mi.rcWork.left) - px(24)), height = std::min<int>(px(540), (int)(mi.rcWork.bottom - mi.rcWork.top) - px(24));
    SetWindowPos(window, HWND_TOPMOST, mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - width) / 2, mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - height) / 2, width, height, SWP_NOACTIVATE);
    refreshTitle();
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
    std::thread loader;
    try {
        loader = std::thread(loaderMain);
    } catch (...) { return 1; }
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (loader.joinable()) loader.detach(); // shortcut: a loader still waiting on a pipe is left to die with the process
    for (int i = 0; estimatesAlive > 0 && i < 200; ++i) Sleep(25); // stopped in WM_DESTROY, they end at the next strip
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}

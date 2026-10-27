#include <winsock2.h>
#include "common.hpp"
#include <tlhelp32.h>
#include "paths.hpp"
#include "strings.hpp"
#include "ui_kit.hpp"
#include "vsync.hpp"
#include "crash_handler.hpp"
#include "actions_model.hpp"
#include "actions_image.hpp"
#include "actions_rename.hpp"
#include "actions_pdfjob.hpp"
#include "actions_zip.hpp"
#include "actions_tar.hpp"
#include "actions_inspect.hpp"
#include "actions_organize.hpp"
#include "actions_media.hpp"
#include "actions_ocr.hpp"
#include "actions_qrjob.hpp"
#include "explorer_selection.hpp"
#include "config_transaction.hpp"
#include "text_field.hpp"
#include <shellapi.h>
#include <shobjidl.h>
#include <condition_variable>
#include <ctime>
#include <memory>
#include <map>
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
enum Id { IdClose = 1, IdCancel, IdFolder, IdDone, IdChange, IdReset, IdStart, IdBack, IdHistory, IdCopy, IdUndo, IdField = 50, IdAction = 100, IdPreset = 200 };
enum class Phase { Loading, Choose, Options, Rename, Pages, History, Running, Finished };
struct Job {
    std::wstring path, leaf, message, warning, output, detail;
    actions::FileKind kind = actions::FileKind::Unknown;
    actions::JobState state = actions::JobState::Queued;
    uint64_t before = 0, after = 0;
    uint64_t stamp = 0; // last change, local FILETIME ticks (the preview of Sort into folders)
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
static std::map<int, float> hoverAmounts;
static float popupProgress = 0;
static bool closing = false;
static RECT popupRest{};
static int dpi = 96, hotId = 0, selection = 0, scroll = 0;
static int chooseScroll = 0;
static bool revealSelection = false;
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
static HWND explorerTop = nullptr, explorerFocus = nullptr; // --explorer: the selection is read from that Explorer window/desktop
static HANDLE listPipe = nullptr;
static textfield::Field fields[3]; // Rename: template, find, replace
static int focus = 0, fieldScroll[3]{};
static std::vector<actions::RenameEntry> renamePlan;
static bool appendJobs = false;
static bool undone = false; // Sort into folders: the files were put back
static int undoneCount = 0;
static std::thread loader;
static std::vector<actions::HistoryEntry> history;
static int px(int n) { return MulDiv(n, dpi, 96); }
static void wake() {
    if (!frames.running()) frames.start(window, WM_TIMER, AnimTimer);
    frames.enable(true);
}
static std::wstring estimateText();
static void startClose() {
    if (closing) return;
    if (popupProgress >= 1) GetWindowRect(window, &popupRest);
    closing = true;
    press.up();
    wake();
}
static std::wstring renameSummary();
static bool pagesValid();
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
    if (phase == Phase::Rename) return renameSummary();
    if (phase == Phase::Pages && chosen && chosen->op == actions::Op::Trim) return pagesValid() ? tr::pick(L"The part to keep", L"Какой отрезок оставить") : tr::pick(L"Write it like 0:10-0:25 (minutes:seconds)", L"Запишите так: 0:10-0:25 (минуты:секунды)");
    if (phase == Phase::Pages) return pagesValid() ? tr::pick(L"Pages to keep, in this order", L"Страницы по порядку, как записано") : tr::pick(L"Write pages like 1-3, 5, 8-", L"Запишите страницы так: 1-3, 5, 8-");
    if (phase == Phase::History) return tr::pick(L"History", L"История");
    if (phase == Phase::Running) {
        std::wstring text = std::to_wstring(finishedCount) + L" / " + std::to_wstring(total);
        if (pausedWorkers > 0) text += tr::pick(L"  ·  paused: a game is running", L"  ·  пауза: запущена игра");
        return text;
    }
    if (undone) return std::to_wstring(undoneCount) + std::wstring(tr::pick(L" files moved back", L" файлов возвращено на место"));
    auto op = chosen ? chosen->op : actions::Op::Convert;
    std::wstring text = cancelled ? tr::pick(L"Cancelled", L"Отменено") : tr::pick(L"Done", L"Готово");
    text += L": " + std::to_wstring(done) +
            (op == actions::Op::Compress ? tr::pick(L" compressed, ", L" сжато, ") : op == actions::Op::Rename ? tr::pick(L" renamed, ", L" переименовано, ") : op == actions::Op::Resize ? tr::pick(L" resized, ", L" изменено, ") : op == actions::Op::Pdf ? tr::pick(L" pages added, ", L" страниц добавлено, ") : op == actions::Op::Merge ? tr::pick(L" PDFs merged, ", L" PDF объединено, ") : op == actions::Op::Extract ? tr::pick(L" extracted, ", L" извлечено, ") : op == actions::Op::Split ? tr::pick(L" split, ", L" разделено, ") : op == actions::Op::Zip ? tr::pick(L" files added, ", L" файлов добавлено, ") : op == actions::Op::Unzip ? tr::pick(L" extracted, ", L" распаковано, ") : op == actions::Op::Pack ? tr::pick(L" files added, ", L" файлов добавлено, ") : op == actions::Op::Untar ? tr::pick(L" extracted, ", L" распаковано, ") : op == actions::Op::Clean ? tr::pick(L" cleaned, ", L" очищено, ") : op == actions::Op::Inspect ? tr::pick(L" checked, ", L" проверено, ") : op == actions::Op::Organize ? tr::pick(L" sorted, ", L" разложено, ") : op == actions::Op::Audio ? tr::pick(L" extracted, ", L" извлечено, ") : op == actions::Op::Trim ? tr::pick(L" trimmed, ", L" обрезано, ") : op == actions::Op::Ocr ? tr::pick(L" recognised, ", L" распознано, ") : op == actions::Op::Qr ? tr::pick(L" read, ", L" прочитано, ") : tr::pick(L" converted, ", L" сконвертировано, ")) +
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
        auto op = params.action->op;
        auto result = op == actions::Op::Qr ? actionsqr::read(path, cancel, outFolder) : op == actions::Op::Ocr ? actionsocr::recognize(path, cancel, outFolder) : op == actions::Op::Video ? actionsmedia::transcode(path, actionsmedia::Mode::Mp4, 0, -1, cancel, outFolder) : op == actions::Op::Audio ? actionsmedia::transcode(path, actionsmedia::Mode::Audio, 0, -1, cancel, outFolder) : op == actions::Op::Trim ? actionsmedia::transcode(path, actionsmedia::Mode::Trim, params.trimStartMs, params.trimEndMs, cancel, outFolder) : op == actions::Op::Organize ? actionsorganize::sort(path, params.organizeMode, outFolder, cancel) : op == actions::Op::Clean ? actionsinspect::clean(path, cancel, outFolder) : op == actions::Op::Inspect ? actionsinspect::inspect(path, cancel) : op == actions::Op::Unzip ? actionszip::extract(path, cancel, outFolder) : op == actions::Op::Untar ? actionstar::extract(path, cancel, outFolder) : op == actions::Op::Extract || op == actions::Op::Split ? actionspdfjob::process(path, params, cancel, outFolder) : actionsimage::process(path, params, cancel, outFolder, reserve);
        releaseBudget(held);
        {
            std::lock_guard<std::mutex> guard(lock);
            auto& job = jobs[i];
            if (result.cancelled) setState(job, JobState::Cancelled);
            else if (result.skipped) { job.message = result.error; setState(job, JobState::Skipped); }
            else if (result.ok) {
                job.output = result.output;
                job.warning = result.warning;
                job.detail = result.detail;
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
    if (action->op == actions::Op::Compress || action->op == actions::Op::Resize || action->op == actions::Op::Organize) writeConfigValue(configPath.c_str(), L"actions", (std::wstring(L"preset.") + action->id).c_str(), std::to_wstring(preset).c_str());
    if (action->op == actions::Op::Organize) params.organizeMode = std::clamp(preset, 0, actions::OrganizeModes - 1);
    if (action->op == actions::Op::Compress) params.compressQuality = actions::CompressQuality[std::clamp(preset, 0, 2)];
    if (action->op == actions::Op::Resize) params.resizeTarget = actions::ResizeTarget[std::clamp(preset, 0, 3)];
    cancel = false;
    cancelled = false;
    undone = false;
    undoneCount = 0;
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
// "Combine into PDF": one worker builds one file from all the jobs (in list order). The pages are in the file when it is placed, so a job
// becomes Done only then; a picture that cannot be read fails alone.
static void pdfMain() {
    using actions::JobState;
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    std::vector<std::wstring> sources;
    for (const auto& j : jobs) sources.push_back(j.path);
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
    auto onStart = [](size_t i) {
        waitWhileGame();
        {
            std::lock_guard<std::mutex> guard(lock);
            setState(jobs[i], JobState::Running);
        }
        PostMessageW(window, WM_PROGRESS, 0, 0);
    };
    auto onEnd = [](size_t i, const actionsimage::Result& r) {
        if (!r.ok) {
            std::lock_guard<std::mutex> guard(lock);
            jobs[i].message = r.error;
            setState(jobs[i], r.cancelled ? JobState::Cancelled : JobState::Failed);
        }
        PostMessageW(window, WM_PROGRESS, 0, 0);
    };
    std::vector<actionsimage::Result> per;
    auto total = chosen->op == actions::Op::Merge ? actionspdfjob::merge(sources, cancel, outFolder, onStart, onEnd, per)
                                                  : chosen->op == actions::Op::Zip ? actionszip::create(sources, cancel, outFolder, onStart, onEnd, per)
                                                  : chosen->op == actions::Op::Pack ? actionstar::pack(sources, chosen->ext, cancel, outFolder, onStart, onEnd, per)
                                                  : actionsimage::makePdf(sources, params, cancel, outFolder, reserve, [&held] { releaseBudget(held); held = 0; }, onStart, onEnd, per);
    {
        std::lock_guard<std::mutex> guard(lock);
        for (size_t i = 0; i < jobs.size() && i < per.size(); ++i) {
            auto& job = jobs[i];
            if (actions::finished(job.state)) continue;
            if (total.cancelled || cancel) setState(job, JobState::Cancelled);
            else if (per[i].ok && total.ok) {
                job.output = total.output;
                job.warning = per[i].warning;
                job.before = per[i].before;
                job.after = per[i].after;
                setState(job, JobState::Done);
            } else {
                job.message = total.error.empty() ? per[i].error : total.error;
                setState(job, JobState::Failed);
            }
        }
    }
    if (com) CoUninitialize();
    if (--liveWorkers == 0) PostMessageW(window, WM_FINISHED, 0, 0);
}
static void startPdf(const actions::Action* action) {
    if (phase == Phase::Running || !action) return;
    stopEstimate();
    chosen = action;
    params.action = action;
    cancel = false;
    cancelled = false;
    phase = Phase::Running;
    scroll = 0;
    measureBudget();
    peakWorkers = 0;
    liveWorkers = 1;
    try {
        workers.emplace_back(pdfMain);
    } catch (...) {
        liveWorkers = 0;
        PostMessageW(window, WM_FINISHED, 0, 0);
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
    if (!chosen || chosen->op == actions::Op::Organize) return; // its preview is computed from the list, see organizeText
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
static int presetCount();
static void openOptions(const actions::Action* action) {
    chosen = action;
    preset = std::clamp(number(configPath.c_str(), L"actions", (std::wstring(L"preset.") + action->id).c_str(), action->op == actions::Op::Organize ? 0 : 1, 0, 3), 0, presetCount() - 1); // the last one used
    phase = Phase::Options;
    startEstimate();
}
// ---- Rename --------------------------------------------------------------------------------------------------------------------
static const actions::Action* renameAction() { return actions::byId(L"rename"); }
static void replan() {
    actions::RenameSpec spec;
    spec.tmpl = fields[0].text;
    spec.find = fields[1].text;
    spec.replace = fields[2].text;
    std::vector<std::wstring> paths;
    for (const auto& j : jobs) paths.push_back(j.path);
    // shortcut: one attribute query per file on the UI thread while typing; move it to a thread for thousands of files on a network drive
    renamePlan = actions::planRename(paths, spec, [](const std::wstring& p) { return actionsimage::exists(p); });
}
static std::wstring renameSummary() {
    int ok = 0, bad = 0;
    for (const auto& e : renamePlan) {
        ok += e.status == actions::RenameStatus::Ok;
        bad += actions::renameError(e.status);
    }
    if (bad) return std::wstring(tr::pick(L"Problems: ", L"Проблем: ")) + std::to_wstring(bad) + tr::pick(L"  ·  fix them to continue", L"  ·  исправьте, чтобы продолжить");
    return std::wstring(tr::pick(L"Will be renamed: ", L"Будет переименовано: ")) + std::to_wstring(ok);
}
static std::wstring renameProblem(actions::RenameStatus s) {
    using actions::RenameStatus;
    switch (s) {
        case RenameStatus::Same: return tr::pick(L"unchanged", L"без изменений");
        case RenameStatus::Empty: return tr::pick(L"the name would be empty", L"имя было бы пустым");
        case RenameStatus::Invalid: return tr::pick(L"not allowed in a Windows file name", L"недопустимо для имени файла Windows");
        case RenameStatus::Duplicate: return tr::pick(L"the same new name as another file", L"такое же новое имя у другого файла");
        case RenameStatus::Exists: return tr::pick(L"a file with this name already exists", L"файл с таким именем уже есть");
        case RenameStatus::BadPattern: return tr::pick(L"the search pattern is not valid", L"шаблон поиска записан неверно");
        default: return L"";
    }
}
static void openRename() {
    chosen = renameAction();
    fields[0].setText(ini(configPath.c_str(), L"actions", L"renameTemplate", L"{name}"));
    fields[1].setText(ini(configPath.c_str(), L"actions", L"renameFind", L""));
    fields[2].setText(ini(configPath.c_str(), L"actions", L"renameReplace", L""));
    focus = 0;
    phase = Phase::Rename;
    replan();
}
static void saveRenameFields() { // the last template is the preset of the next run
    writeConfigValue(configPath.c_str(), L"actions", L"renameTemplate", fields[0].text.c_str());
    writeConfigValue(configPath.c_str(), L"actions", L"renameFind", fields[1].text.c_str());
    writeConfigValue(configPath.c_str(), L"actions", L"renameReplace", fields[2].text.c_str());
}
// ---- Extract pages -------------------------------------------------------------------------------------------------------------
// One text field (fields[0]) with the page list; the same list goes to every selected PDF.
static bool pagesValid() { return chosen && chosen->op == actions::Op::Trim ? actions::parseTimeRange(fields[0].text).ok : actions::parsePageRanges(fields[0].text).ok; }
static void openPages(const actions::Action* action) {
    chosen = action;
    fields[0].setText(ini(configPath.c_str(), L"actions", action->op == actions::Op::Trim ? L"trim" : L"pages", action->op == actions::Op::Trim ? L"0:00-0:10" : L"1"));
    focus = 0;
    fields[0].selectAll(); // typing replaces the remembered list
    phase = Phase::Pages;
}
static void startPages() {
    if (phase != Phase::Pages || !pagesValid()) return;
    writeConfigValue(configPath.c_str(), L"actions", chosen->op == actions::Op::Trim ? L"trim" : L"pages", fields[0].text.c_str());
    if (chosen->op == actions::Op::Trim) {
        auto range = actions::parseTimeRange(fields[0].text);
        params.trimStartMs = range.startMs;
        params.trimEndMs = range.endMs;
    } else
        params.pages = actions::parsePageRanges(fields[0].text);
    phase = Phase::Options; // startRun refuses nothing here; it switches to Running
    startRun(chosen);
}
// Renames in place, never replacing a file. A free name is a direct move; a chain (a to b, b to c) or a case-only change goes through a
// temp name in the same folder first. A file ends up renamed or untouched; Cancel rolls the temp names back.
static void renameMain(std::vector<actions::RenameEntry> plan) {
    using actions::JobState;
    using actions::RenameStatus;
    DWORD pid = GetCurrentProcessId();
    std::vector<std::wstring> sources;
    for (const auto& e : plan) sources.push_back(actions::lowerAscii(e.from));
    auto finish = [&](size_t i, JobState state, const std::wstring& output, const wchar_t* en = nullptr, const wchar_t* ru = nullptr) {
        std::lock_guard<std::mutex> guard(lock);
        jobs[i].output = output;
        if (en) jobs[i].message = tr::pick(en, ru);
        setState(jobs[i], state);
    };
    auto move = [](const std::wstring& from, const std::wstring& to) { return MoveFileExW(actionsimage::longPath(from).c_str(), actionsimage::longPath(to).c_str(), 0) != 0; };
    std::vector<std::pair<size_t, std::wstring>> temps; // entry, temp name
    for (size_t i = 0; i < plan.size(); ++i) {
        if (plan[i].status != RenameStatus::Ok) continue;
        if (cancel) {
            finish(i, JobState::Cancelled, L"");
            continue;
        }
        {
            std::lock_guard<std::mutex> guard(lock);
            setState(jobs[i], JobState::Running);
        }
        PostMessageW(window, WM_PROGRESS, 0, 0);
        auto target = actions::lowerAscii(plan[i].to);
        bool chain = target == sources[i] || std::find(sources.begin(), sources.end(), target) != sources.end();
        if (!chain) {
            if (move(plan[i].from, plan[i].to)) finish(i, JobState::Done, plan[i].to);
            else finish(i, JobState::Failed, L"", L"Cannot rename: the file is in use or access is denied", L"Не удалось переименовать: файл занят или нет доступа");
            continue;
        }
        auto temp = actions::parentOf(plan[i].from) + L".~shellarchy-" + std::to_wstring(pid) + L"-" + std::to_wstring(i) + L".tmp";
        if (move(plan[i].from, temp)) temps.emplace_back(i, temp);
        else finish(i, JobState::Failed, L"", L"Cannot rename: the file is in use or access is denied", L"Не удалось переименовать: файл занят или нет доступа");
    }
    if (cancel) {
        for (auto& [i, temp] : temps) {
            move(temp, plan[i].from);
            finish(i, JobState::Cancelled, L"");
        }
        temps.clear();
    }
    for (auto& [i, temp] : temps) { // not cancellable: a handful of renames
        if (move(temp, plan[i].to)) finish(i, JobState::Done, plan[i].to);
        else {
            move(temp, plan[i].from);
            finish(i, JobState::Failed, L"", L"Cannot rename: the new name is taken or access is denied", L"Не удалось переименовать: имя занято или нет доступа");
        }
    }
    if (--liveWorkers == 0) PostMessageW(window, WM_FINISHED, 0, 0);
}
static void startRename() {
    if (phase != Phase::Rename || !actions::renameStartable(renamePlan)) return;
    saveRenameFields();
    chosen = renameAction();
    cancel = false;
    cancelled = false;
    scroll = 0;
    peakWorkers = 0;
    {
        std::lock_guard<std::mutex> guard(lock);
        for (size_t i = 0; i < jobs.size() && i < renamePlan.size(); ++i)
            if (renamePlan[i].status == actions::RenameStatus::Same) {
                jobs[i].message = renameProblem(actions::RenameStatus::Same);
                setState(jobs[i], actions::JobState::Skipped);
            }
    }
    phase = Phase::Running;
    liveWorkers = 1;
    try {
        workers.emplace_back(renameMain, renamePlan);
    } catch (...) {
        liveWorkers = 0;
        PostMessageW(window, WM_FINISHED, 0, 0);
    }
    refreshTitle();
    InvalidateRect(window, nullptr, FALSE);
}
// ---- History ---------------------------------------------------------------------------------------------------------------------
// %APPDATA%\Shellarchy\actions-history, UTF-8, one line per run, newest first. Two windows finishing together: the last write wins.
static std::wstring historyPath() {
    if (auto fake = _wgetenv(L"SHELLARCHY_ACTIONS_HISTORY")) return fake;
    auto dir = paths::roamingAppData();
    if (dir.empty()) return L"";
    dir += L"\\Shellarchy";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\actions-history";
}
static std::vector<actions::HistoryEntry> readHistory() {
    std::vector<actions::HistoryEntry> list;
    auto path = historyPath();
    HANDLE f = path.empty() ? INVALID_HANDLE_VALUE : CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return list;
    std::string bytes(1 << 20, '\0'); // 50 short lines; a larger file is cut
    DWORD got = 0;
    ReadFile(f, bytes.data(), (DWORD)bytes.size(), &got, nullptr);
    CloseHandle(f);
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)got, nullptr, 0);
    std::wstring text(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data(), (int)got, text.data(), n);
    for (size_t at = 0; at < text.size() && list.size() < actions::HistoryLimit;) {
        auto end = text.find(L'\n', at);
        auto line = text.substr(at, end == std::wstring::npos ? end : end - at);
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        actions::HistoryEntry e;
        if (actions::parseHistoryLine(line, e)) list.push_back(e);
        if (end == std::wstring::npos) break;
        at = end + 1;
    }
    return list;
}
static void recordHistory() {
    actions::HistoryEntry e;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (jobs.empty() || !chosen) return;
        e.count = (int)jobs.size();
        for (const auto& j : jobs) {
            e.ok += j.state == actions::JobState::Done;
            e.failed += j.state == actions::JobState::Failed;
        }
        e.first = jobs.front().leaf;
    }
    if (!e.ok && !e.failed) return;
    e.when = (uint64_t)time(nullptr);
    e.id = chosen->id;
    auto list = actions::addHistory(readHistory(), e);
    std::wstring text;
    for (const auto& h : list) text += actions::historyLine(h) + L"\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string bytes(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), (int)text.size(), bytes.data(), n, nullptr, nullptr);
    auto path = historyPath();
    HANDLE f = path.empty() ? INVALID_HANDLE_VALUE : CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD put = 0;
    WriteFile(f, bytes.data(), (DWORD)bytes.size(), &put, nullptr);
    CloseHandle(f);
}
// Shellarchy Files only when it is the chosen file manager (Settings > Experimental) or when Explorer is not running (hot swap, logon
// shell: explorer.exe would start a desktop of its own); otherwise the result is shown in Windows Explorer.
static bool useFilesForFolders() {
    if (!_wcsicmp(ini(configPath.c_str(), L"applications", L"File Manager", L"explorer.exe").c_str(), L"ShellarchyFiles.exe")) return true;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool explorer = false;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok && !explorer; ok = Process32NextW(snapshot, &entry)) explorer = !_wcsicmp(entry.szExeFile, L"explorer.exe");
    CloseHandle(snapshot);
    return !explorer;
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
            if (useFilesForFolders() && GetFileAttributesW(files.c_str()) != INVALID_FILE_ATTRIBUTES) {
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
static int presetCount() { return chosen && chosen->op == actions::Op::Resize ? 4 : 3; } // Organize has 3 as well
// A row of the action list: Convert starts at once, Compress and Resize open their parameters.
static void choose(const actions::Action* action) {
    if (action->op == actions::Op::Convert) startRun(action);
    else if (action->op == actions::Op::Pdf || action->op == actions::Op::Merge || action->op == actions::Op::Zip || action->op == actions::Op::Pack) startPdf(action);
    else if (action->op == actions::Op::Split || action->op == actions::Op::Unzip || action->op == actions::Op::Untar || action->op == actions::Op::Clean || action->op == actions::Op::Inspect || action->op == actions::Op::Video || action->op == actions::Op::Audio || action->op == actions::Op::Ocr || action->op == actions::Op::Qr) startRun(action);
    else if (action->op == actions::Op::Extract || action->op == actions::Op::Trim) openPages(action);
    else if (action->op == actions::Op::Organize) openOptions(action);
    else if (action->op == actions::Op::Rename) openRename();
    else openOptions(action);
}
static void setClipboardText(const std::wstring& text);
static void activate(int id) {
    bool settings = phase == Phase::Choose || phase == Phase::Options || phase == Phase::Pages;
    if (id == IdChange && settings) pickFolder();
    else if (id == IdReset && settings) outFolder.clear();
    else if (id == IdClose || id == IdDone) PostMessageW(window, WM_CLOSE, 0, 0);
    else if (id == IdCancel) requestCancel();
    else if (id == IdFolder) showInFolder();
    else if (id == IdUndo && phase == Phase::Finished && !undone) {
        std::lock_guard<std::mutex> guard(lock);
        for (auto& j : jobs)
            if (j.state == actions::JobState::Done && actionsorganize::undo(j.path, j.output)) ++undoneCount;
        undone = true;
    }
    else if (id == IdCopy && phase == Phase::Finished) {
        std::wstring report;
        {
            std::lock_guard<std::mutex> guard(lock);
            for (const auto& j : jobs)
                if (!j.detail.empty()) report += j.detail + L"\r\n";
        }
        if (!report.empty()) setClipboardText(report);
    }
    else if (id == IdStart && phase == Phase::Options) startRun(chosen);
    else if (id == IdStart && phase == Phase::Rename) startRename();
    else if (id == IdStart && phase == Phase::Pages) startPages();
    else if (id == IdHistory && phase == Phase::Choose) {
        history = readHistory();
        scroll = 0;
        phase = Phase::History;
    } else if (id >= IdField && id < IdField + 3 && (phase == Phase::Rename || phase == Phase::Pages)) focus = id - IdField;
    else if (id == IdBack && (phase == Phase::Options || phase == Phase::Rename || phase == Phase::Pages || phase == Phase::History)) {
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
    std::vector<std::wstring> paths = std::move(listFromArgs);
    listFromArgs.clear();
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
    if (explorerTop) { // folders are left out; "%1 %*" from the classic menu may repeat a path
        auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        for (auto& p : explorersel::get(explorerTop, explorerFocus ? explorerFocus : explorerTop)) paths.push_back(p);
        if (SUCCEEDED(com)) CoUninitialize();
    }
    {
        std::vector<std::wstring> unique;
        for (auto& p : paths) {
            auto attributes = GetFileAttributesW(p.c_str());
            bool folder = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
            if (!folder && std::none_of(unique.begin(), unique.end(), [&](const std::wstring& o) { return actions::lowerAscii(o) == actions::lowerAscii(p); })) unique.push_back(p);
        }
        paths = std::move(unique);
    }
    std::vector<Job> loaded;
    for (const auto& p : paths) {
        Job job;
        job.path = p;
        job.leaf = actions::leafOf(p);
        job.kind = actionsimage::sniff(p);
        WIN32_FILE_ATTRIBUTE_DATA times{};
        if (GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &times)) job.stamp = actionsorganize::localTicks(times.ftLastWriteTime);
        if (job.kind == actions::FileKind::Unknown) job.kind = actions::kindFromExtension(p); // a damaged picture stays a picture and fails visibly
        loaded.push_back(std::move(job));
    }
    {
        std::lock_guard<std::mutex> guard(lock);
        if (!appendJobs) jobs = std::move(loaded);
        else
            for (auto& job : loaded) { // files dropped on the window join the list once
                auto key = actions::lowerAscii(job.path);
                if (std::none_of(jobs.begin(), jobs.end(), [&](const Job& o) { return actions::lowerAscii(o.path) == key; })) jobs.push_back(std::move(job));
            }
    }
    PostMessageW(window, WM_LISTED, 0, 0);
}
// ---- Drawing --------------------------------------------------------------------------------------------------------------------
static void drawButton(const ui::Canvas& c, RECT box, int id, const std::wstring& caption, ui::Kind kind, bool disabled = false) {
    hits.push_back({box, id});
    ui::State state;
    state.hot = hoverAmounts[id];
    state.disabled = disabled;
    state.pressed = press.of(id);
    ui::button(c, render::rect(box), caption, kind, state);
}
static std::wstring presetLabel(int i) {
    if (chosen && chosen->op == actions::Op::Organize) {
        const wchar_t* names[3][2] = {{L"By file type", L"По типу файла"}, {L"By month", L"По месяцам"}, {L"By extension", L"По расширению"}};
        return tr::pick(names[i][0], names[i][1]);
    }
    if (chosen && chosen->op == actions::Op::Resize) {
        int target = actions::ResizeTarget[i];
        return target < 0 ? std::to_wstring(-target) + L"%" : std::to_wstring(target) + L" px";
    }
    const wchar_t* names[3][2] = {{L"High quality", L"Высокое качество"}, {L"Balanced", L"Баланс"}, {L"Smallest", L"Сильное сжатие"}};
    return tr::pick(names[i][0], names[i][1]);
}
static std::wstring runningText() {
    if (chosen->op == actions::Op::Zip) return tr::pick(L"Adding to ZIP", L"Добавление в ZIP");
    if (chosen->op == actions::Op::Unzip) return tr::pick(L"Extracting", L"Распаковка");
    if (chosen->op == actions::Op::Pack) return tr::pick(L"Adding to archive", L"Добавление в архив");
    if (chosen->op == actions::Op::Untar) return tr::pick(L"Extracting", L"Распаковка");
    if (chosen->op == actions::Op::Clean) return tr::pick(L"Removing metadata", L"Удаление метаданных");
    if (chosen->op == actions::Op::Inspect) return tr::pick(L"Reading files", L"Чтение файлов");
    if (chosen->op == actions::Op::Organize) return tr::pick(L"Sorting into folders", L"Раскладка по папкам");
    if (chosen->op == actions::Op::Video) return tr::pick(L"Converting to MP4", L"Конвертация в MP4");
    if (chosen->op == actions::Op::Audio) return tr::pick(L"Extracting audio", L"Извлечение звука");
    if (chosen->op == actions::Op::Trim) return tr::pick(L"Trimming", L"Обрезка");
    if (chosen->op == actions::Op::Ocr) return tr::pick(L"Recognising text", L"Распознавание текста");
    if (chosen->op == actions::Op::Qr) return tr::pick(L"Reading QR codes", L"Чтение QR-кодов");
    if (chosen->op == actions::Op::Compress) return tr::pick(L"Compressing", L"Сжатие");
    if (chosen->op == actions::Op::Resize) return std::wstring(tr::pick(L"Resizing to ", L"Размер: ")) + presetLabel(std::clamp(preset, 0, 3));
    return std::wstring(tr::pick(L"Converting to ", L"Конвертация в ")) + (chosen->en + 11); // "Convert to PNG" -> "PNG"
}
// "Before 24.1 MB → after ≈ 6.3 MB (−74%)"
static std::wstring organizeText() {
    std::vector<std::wstring> leaves;
    std::vector<uint64_t> stamps;
    for (const auto& j : jobs) leaves.push_back(j.leaf), stamps.push_back(j.stamp);
    auto counts = actions::organizeCounts(std::clamp(preset, 0, actions::OrganizeModes - 1), leaves, stamps, tr::russian());
    std::wstring text = std::to_wstring(jobs.size()) + tr::pick(L" files → folders: ", L" файлов → папок: ") + std::to_wstring(counts.size()) + L"  (";
    for (size_t i = 0; i < counts.size() && i < 3; ++i) text += (i ? L", " : L"") + counts[i].folder + L" " + std::to_wstring(counts[i].count);
    if (counts.size() > 3) text += L"…";
    return text + L")";
}
static std::wstring estimateText() {
    if (chosen && chosen->op == actions::Op::Organize) return organizeText();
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
    ui::State closeState;
    closeState.hot = hoverAmounts[IdClose];
    closeState.pressed = press.of(IdClose);
    ui::button(c, render::rect(closeBox), L"×", ui::Kind::Normal, closeState);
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
        std::wstring hint = chosen->op == actions::Op::Organize
                                ? tr::pick(L"The files are MOVED into sub-folders next to them, nothing is overwritten (a taken name becomes “name (2)”). Undo is on the last page.",
                                           L"Файлы ПЕРЕМЕЩАЮТСЯ в подпапки рядом с ними, ничего не перезаписывается (занятое имя станет «имя (2)»). Отменить можно на последней странице.")
                            : chosen->op == actions::Op::Compress
                                ? tr::pick(L"JPEG loses a little quality, PNG is re-packed without loss. A file that would not get smaller is left as it is. The result is saved as “name-min”.",
                                           L"JPEG теряет немного качества, PNG пережимается без потерь. Если файл не станет меньше, он останется как есть. Результат сохраняется как «имя-min».")
                                : tr::pick(L"By the long side, the proportions are kept. Smaller pictures are not enlarged. The result is saved as “",
                                           L"По длинной стороне, пропорции сохраняются. Картинки меньше этого размера не увеличиваются. Результат сохраняется как «") +
                                      actions::outputStem(tr::pick(L"name", L"имя"), *chosen, actions::ResizeTarget[std::clamp(preset, 0, 3)]) + tr::pick(L"”.", L"».");
        c.paragraph(hint, RECT{body.left, body.top, body.right, body.top + px(80)}, ui::font::Caption, c.fg(ui::alpha::Hint));
    } else if (phase == Phase::Pages) {
        saveRow();
        body.top += px(8);
        bool trim = chosen && chosen->op == actions::Op::Trim;
        c.text(trim ? tr::pick(L"Part  (0:10-0:25; 1:30- to the end; -45 first 45 s)", L"Отрезок  (0:10-0:25; 1:30- до конца; -45 первые 45 с)") : tr::pick(L"Pages  (1-3, 5, 8- means 1 to 3, 5, and 8 to the end)", L"Страницы  (1-3, 5, 8- — с 1 по 3, 5 и с 8 до конца)"), RECT{body.left, body.top, body.right, body.top + px(18)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
        RECT box{body.left, body.top + px(19), body.right, body.top + px(19 + 32)};
        hits.push_back({box, IdField});
        auto field = render::rect(box);
        ui::field(c, field, true);
        auto& f = fields[0];
        float size = ui::font::Text * style.s, textLeft = field.left + px(10), textRight = field.right - px(10), visible = textRight - textLeft;
        auto before = [&](size_t n) { return n ? ui::measure(c.write, f.text.substr(0, n), style.face, size) : 0.f; };
        float caretX = before(f.caret);
        if (caretX - fieldScroll[0] > visible - px(6)) fieldScroll[0] = (int)(caretX - visible + px(6));
        if (caretX - fieldScroll[0] < 0) fieldScroll[0] = (int)caretX;
        if (before(f.text.size()) <= visible) fieldScroll[0] = 0;
        rt->PushAxisAlignedClip(D2D1::RectF(textLeft, field.top + px(3), textRight, field.bottom - px(3)), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        if (f.hasSelection()) c.fill(D2D1::RectF(textLeft - fieldScroll[0] + before(f.begin()), field.top + px(6), textLeft - fieldScroll[0] + before(f.end()), field.bottom - px(6)), 3, c.accent(.4f));
        c.text(f.text, RECT{(LONG)(textLeft - fieldScroll[0]), box.top, (LONG)(textRight + 4000), box.bottom}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
        c.line(D2D1::Point2F(textLeft - fieldScroll[0] + caretX, field.top + px(7)), D2D1::Point2F(textLeft - fieldScroll[0] + caretX, field.bottom - px(7)), c.fg(.85f), 1.f * style.s);
        rt->PopAxisAlignedClip();
        body.top += px(19 + 32 + 12);
        if (!pagesValid()) c.text(statusText(), RECT{body.left, body.top, body.right, body.top + px(24)}, ui::font::Text, DWRITE_FONT_WEIGHT_SEMI_BOLD, pagesValid() ? c.fg(.95f) : render::color(style.danger));
        body.top += px(30);
        c.paragraph(trim ? tr::pick(L"Each selected video is re-encoded to MP4 (H.264 + AAC) and saved as “name-trim”. Windows must be able to decode the video.", L"Каждое выбранное видео перекодируется в MP4 (H.264 + AAC) и сохраняется как «имя-trim». Windows должна уметь прочитать это видео.") : tr::pick(L"Each selected PDF gets its own result, saved as “name-pages”. A PDF with fewer pages than asked for fails alone; the others are done.",
                             L"Для каждого выбранного PDF получится свой файл «имя-pages». Если в PDF меньше страниц, чем указано, он завершится ошибкой один, остальные будут готовы."),
                    RECT{body.left, body.top, body.right, body.top + px(80)}, ui::font::Caption, c.fg(ui::alpha::Hint));
    } else if (phase == Phase::Rename) {
        const wchar_t* labels[3][2] = {{L"New name  ({name} old name, {n} or {n:3} counter)", L"Новое имя  ({name} старое имя, {n} или {n:3} счётчик)"},
                                       {L"Find (regular expression, optional)", L"Найти (регулярное выражение, можно пусто)"},
                                       {L"Replace with  ($1 is a group)", L"Заменить на  ($1 — группа)"}};
        float size = ui::font::Text * style.s;
        for (int i = 0; i < 3; ++i) {
            c.text(tr::pick(labels[i][0], labels[i][1]), RECT{body.left, body.top, body.right, body.top + px(18)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
            RECT box{body.left, body.top + px(19), body.right, body.top + px(19 + 32)};
            hits.push_back({box, IdField + i});
            auto field = render::rect(box);
            ui::field(c, field, focus == i);
            auto& f = fields[i];
            float textLeft = field.left + px(10), textRight = field.right - px(10), visible = textRight - textLeft;
            auto before = [&](size_t n) { return n ? ui::measure(c.write, f.text.substr(0, n), style.face, size) : 0.f; };
            float caretX = before(f.caret);
            if (caretX - fieldScroll[i] > visible - px(6)) fieldScroll[i] = (int)(caretX - visible + px(6));
            if (caretX - fieldScroll[i] < 0) fieldScroll[i] = (int)caretX;
            if (before(f.text.size()) <= visible) fieldScroll[i] = 0;
            rt->PushAxisAlignedClip(D2D1::RectF(textLeft, field.top + px(3), textRight, field.bottom - px(3)), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            if (f.hasSelection()) c.fill(D2D1::RectF(textLeft - fieldScroll[i] + before(f.begin()), field.top + px(6), textLeft - fieldScroll[i] + before(f.end()), field.bottom - px(6)), 3, c.accent(.4f));
            c.text(f.text, RECT{(LONG)(textLeft - fieldScroll[i]), box.top, (LONG)(textRight + 4000), box.bottom}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
            if (focus == i) c.line(D2D1::Point2F(textLeft - fieldScroll[i] + caretX, field.top + px(7)), D2D1::Point2F(textLeft - fieldScroll[i] + caretX, field.bottom - px(7)), c.fg(.85f), 1.f * style.s);
            rt->PopAxisAlignedClip();
            body.top += px(19 + 32 + 8);
        }
        body.top += px(4);
        ui::divider(c, (float)body.left, (float)body.right, (float)body.top);
        body.top += px(6);
        int rowH = px(40);
        rt->PushAxisAlignedClip(render::rect(body), D2D1_ANTIALIAS_MODE_ALIASED);
        size_t shown = 0, room = (size_t)std::max(0, (int)(body.bottom - body.top) / rowH), fit = renamePlan.size() <= room ? room : (size_t)std::max(0, (int)(body.bottom - body.top - px(20)) / rowH);
        for (const auto& e : renamePlan) {
            RECT row{body.left + px(4), body.top + (LONG)shown * rowH, body.right, body.top + (LONG)(shown + 1) * rowH};
            if (shown >= fit) break;
            ++shown;
            bool bad = actions::renameError(e.status), same = e.status == actions::RenameStatus::Same;
            c.text(actions::leafOf(e.from), RECT{row.left, row.top + px(2), row.right, row.top + px(21)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
            std::wstring line = bad || same ? renameProblem(e.status) : L"→ " + actions::leafOf(e.to);
            if (bad && !e.to.empty() && e.status != actions::RenameStatus::BadPattern) line = L"→ " + actions::leafOf(e.to) + L"  ·  " + line;
            c.text(line, RECT{row.left, row.top + px(20), row.right, row.top + px(39)}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, bad ? render::color(style.danger) : same ? c.fg(ui::alpha::Hint) : c.fg(.95f));
        }
        if (shown < renamePlan.size())
            c.text(L"… " + std::to_wstring(renamePlan.size() - shown) + tr::pick(L" more", L" ещё"), RECT{body.left + px(4), body.bottom - px(20), body.right, body.bottom}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
        rt->PopAxisAlignedClip();
    } else if (phase == Phase::History) {
        int rowH = px(46), view = body.bottom - body.top, total = (int)history.size() * rowH;
        scroll = std::clamp(scroll, 0, std::max(0, total - view));
        if (history.empty()) c.text(tr::pick(L"Nothing yet", L"Пока ничего нет"), body, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.7f), DWRITE_TEXT_ALIGNMENT_CENTER);
        rt->PushAxisAlignedClip(render::rect(body), D2D1_ANTIALIAS_MODE_ALIASED);
        for (size_t i = 0; i < history.size(); ++i) {
            int top = body.top + (int)i * rowH - scroll;
            if (top + rowH < body.top || top > body.bottom) continue;
            const auto& h = history[i];
            std::wstring name = h.id;
            if (auto* action = actions::byId(h.id)) {
                name = tr::pick(action->en, action->ru);
                if (!name.empty() && name.back() == L'…') name.pop_back();
            }
            time_t when = (time_t)h.when;
            tm local{};
            localtime_s(&local, &when);
            wchar_t stamp[32]{};
            wcsftime(stamp, 32, L"%d.%m.%Y %H:%M", &local);
            c.text(name + L"  ·  " + stamp, RECT{body.left + px(8), top + px(3), body.right - px(8), top + px(24)}, ui::font::Text, DWRITE_FONT_WEIGHT_NORMAL, c.fg(.95f));
            std::wstring line = h.first + (h.count > 1 ? L" +" + std::to_wstring(h.count - 1) : L"") + L"  ·  " + std::to_wstring(h.ok) + L" ✓" + (h.failed ? L"  " + std::to_wstring(h.failed) + L" ✗" : L"");
            c.text(line, RECT{body.left + px(8), top + px(24), body.right - px(8), top + px(42)}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
        }
        rt->PopAxisAlignedClip();
    } else if (phase == Phase::Choose) {
        int rowH = px(44);
        saveRow();
        int view = body.bottom - body.top, total = (int)available.size() * rowH;
        if (revealSelection) { // arrow keys: bring the highlighted row into view; the wheel is free to scroll away from it afterwards
            if (selection * rowH < chooseScroll) chooseScroll = selection * rowH;
            if ((selection + 1) * rowH > chooseScroll + view) chooseScroll = (selection + 1) * rowH - view;
            revealSelection = false;
        }
        chooseScroll = std::clamp(chooseScroll, 0, std::max(0, total - view));
        rt->PushAxisAlignedClip(render::rect(body), D2D1_ANTIALIAS_MODE_ALIASED);
        for (size_t i = 0; i < available.size(); ++i) {
            RECT row{body.left, body.top + (LONG)i * rowH - chooseScroll, body.right, body.top + (LONG)(i + 1) * rowH - px(4) - chooseScroll};
            if (row.bottom < body.top || row.top > body.bottom) continue;
            RECT hit{row.left, std::max(row.top, body.top), row.right, std::min(row.bottom, body.bottom)};
            hits.push_back({hit, IdAction + (int)i});
            ui::State state;
            state.hot = hoverAmounts[IdAction + (int)i];
            state.pressed = press.of(IdAction + (int)i);
            if (style.clarity) {
                // Pointer and keyboard selection share the same animated amount; the row's boolean selected
                // shortcut would otherwise make its solid accent appear instantly on every mouse move.
                auto box = ui::pressedBox(render::rect(row), state.pressed, style.s);
                c.fill(box, ui::radius::Row, c.accent(state.hot));
                auto rowStyle = style;
                rowStyle.fg = ui::blend(style.fg, style.onAccent, (int)(100 * state.hot));
                ui::Canvas rowCanvas{rt, device.write, rowStyle};
                state.hot = 0;
                ui::row(rowCanvas, render::rect(row), tr::pick(available[i]->en, available[i]->ru), available[i]->ext, nullptr, false, state);
            } else
                ui::row(c, render::rect(row), tr::pick(available[i]->en, available[i]->ru), available[i]->ext, nullptr, false, state);
            if (hoverAmounts[IdAction + (int)i] != ((int)i == selection ? 1.f : 0.f)) wake();
        }
        rt->PopAxisAlignedClip();
        if (total > view) { // a thin scroll mark: the list is longer than the window
            float thumb = (float)view * view / total, top = (float)body.top + (float)(view - thumb) * chooseScroll / (float)(total - view);
            c.fill(D2D1::RectF((float)body.right - 3 * style.s, top, (float)body.right - style.s, top + thumb), 1.5f, c.fg(.28f));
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
                case JobState::Done: state = L"✓ " + std::wstring(tr::pick(L"Done", L"Готово")); ink = c.accent(); line = chosen && chosen->op == actions::Op::Inspect ? std::wstring() : chosen && chosen->op == actions::Op::Organize ? L"→ " + actions::leafOf(actionsimage::parentOf(j.output)) + L"\\" + actions::leafOf(j.output) : L"→ " + actions::leafOf(j.output);
                    if (chosen && (chosen->op == actions::Op::Compress || chosen->op == actions::Op::Resize || chosen->op == actions::Op::Pdf || chosen->op == actions::Op::Zip || chosen->op == actions::Op::Pack || chosen->op == actions::Op::Video || chosen->op == actions::Op::Audio || chosen->op == actions::Op::Trim)) line += L"  ·  " + actions::sizeText(j.before, tr::russian()) + L" → " + actions::sizeText(j.after, tr::russian());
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
        if (chosen && chosen->op == actions::Op::Organize && !undone && outFolder.empty()) drawButton(c, RECT{r.right - pad - px(100) - px(12) - px(148) - px(12) - px(148), by, r.right - pad - px(272), by + bh}, IdUndo, tr::pick(L"Undo", L"Вернуть назад"), ui::Kind::Normal);
        if (chosen && (chosen->op == actions::Op::Inspect || chosen->op == actions::Op::Ocr || chosen->op == actions::Op::Qr)) drawButton(c, RECT{r.right - pad - px(100) - px(12) - px(148) - px(12) - px(148), by, r.right - pad - px(272), by + bh}, IdCopy, chosen->op == actions::Op::Ocr || chosen->op == actions::Op::Qr ? tr::pick(L"Copy text", L"Копировать текст") : tr::pick(L"Copy report", L"Копировать отчёт"), ui::Kind::Normal);
    } else if (phase == Phase::Pages) {
        drawButton(c, RECT{r.right - pad - px(150), by, r.right - pad, by + bh}, IdStart, chosen && chosen->op == actions::Op::Trim ? tr::pick(L"Trim", L"Обрезать") : tr::pick(L"Extract", L"Извлечь"), ui::Kind::Primary, !pagesValid());
        drawButton(c, RECT{r.right - pad - px(150) - px(12) - px(100), by, r.right - pad - px(162), by + bh}, IdBack, tr::pick(L"Back", L"Назад"), ui::Kind::Normal);
        c.text(tr::pick(L"Originals are never changed", L"Оригиналы не меняются"), RECT{pad, by, r.right - pad - px(270), by + bh}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    } else if (phase == Phase::Rename) {
        drawButton(c, RECT{r.right - pad - px(150), by, r.right - pad, by + bh}, IdStart, tr::pick(L"Rename", L"Переименовать"), ui::Kind::Primary, !actions::renameStartable(renamePlan));
        drawButton(c, RECT{r.right - pad - px(150) - px(12) - px(100), by, r.right - pad - px(162), by + bh}, IdBack, tr::pick(L"Back", L"Назад"), ui::Kind::Normal);
        c.text(tr::pick(L"Nothing is overwritten", L"Ничего не перезаписывается"), RECT{pad, by, r.right - pad - px(270), by + bh}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    } else if (phase == Phase::History) {
        drawButton(c, RECT{r.right - pad - px(100), by, r.right - pad, by + bh}, IdBack, tr::pick(L"Back", L"Назад"), ui::Kind::Normal);
        } else if (phase == Phase::Options) {
        drawButton(c, RECT{r.right - pad - px(120), by, r.right - pad, by + bh}, IdStart, tr::pick(L"Start", L"Начать"), ui::Kind::Primary);
        drawButton(c, RECT{r.right - pad - px(120) - px(12) - px(100), by, r.right - pad - px(132), by + bh}, IdBack, tr::pick(L"Back", L"Назад"), ui::Kind::Normal);
        c.text(chosen && chosen->op == actions::Op::Organize ? tr::pick(L"Files are moved", L"Файлы перемещаются") : tr::pick(L"Originals are never changed", L"Оригиналы не меняются"), RECT{pad, by, r.right - pad - px(240), by + bh}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
    } else {
        if (phase == Phase::Choose) drawButton(c, RECT{r.right - pad - px(100), by, r.right - pad, by + bh}, IdHistory, tr::pick(L"History", L"История"), ui::Kind::Normal);
        c.text(tr::pick(L"Originals are never changed", L"Оригиналы не меняются"), RECT{pad, by, r.right - pad - px(112), by + bh}, ui::font::Caption, DWRITE_FONT_WEIGHT_NORMAL, c.fg(ui::alpha::Hint));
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
    for (auto& item : hoverAmounts)
        busy |= ui::approach(item.second, item.first == hotId || (phase == Phase::Choose && item.first == IdAction + selection) ? 1.f : 0.f, dt, ui::time::Hover);
    if (popupProgress < 1 || closing) {
        busy |= motion::popupStep(popupProgress, !closing, dt, ui::reducedMotion());
        float visible = ui::ease(popupProgress);
        SetLayeredWindowAttributes(window, 0, (BYTE)(255 * visible), LWA_ALPHA);
        SetWindowPos(window, nullptr, popupRest.left, popupRest.top + (int)ui::popupOffset(visible, style.s), 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        if (closing && popupProgress == 0) { DestroyWindow(window); return; }
    }
    InvalidateRect(window, nullptr, FALSE);
    if (!busy) {
        frames.enable(false);
        lastTick = 0;
    }
}
static void applyScale() {
    style.init(configPath.c_str(), dpi);
}
static std::wstring clipboardText() {
    std::wstring text;
    if (!OpenClipboard(window)) return text;
    if (auto h = GetClipboardData(CF_UNICODETEXT))
        if (auto p = (const wchar_t*)GlobalLock(h)) {
            text = p;
            GlobalUnlock(h);
        }
    CloseClipboard();
    return text;
}
static void setClipboardText(const std::wstring& text) {
    if (!OpenClipboard(window)) return;
    EmptyClipboard();
    if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t))) {
        if (auto p = (wchar_t*)GlobalLock(h)) {
            memcpy(p, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(h);
            if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
        } else
            GlobalFree(h);
    }
    CloseClipboard();
}
// Editing keys of the Rename fields (characters arrive as WM_CHAR).
static void renameKey(UINT key) {
    auto& f = fields[focus];
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, changed = false;
    switch (key) {
        case VK_TAB: if (phase == Phase::Rename) focus = (focus + (shift ? 2 : 1)) % 3; break;
        case VK_RETURN: if (phase == Phase::Pages) startPages(); else startRename(); return;
        case VK_BACK: changed = f.backspace(ctrl); break;
        case VK_DELETE: changed = f.del(ctrl); break;
        case VK_LEFT: f.left(shift, ctrl); break;
        case VK_RIGHT: f.right(shift, ctrl); break;
        case VK_HOME: f.home(shift); break;
        case VK_END: f.finish(shift); break;
        case 'A': if (ctrl) f.selectAll(); break;
        case 'C': if (ctrl && f.hasSelection()) setClipboardText(f.selected()); break;
        case 'X': if (ctrl && f.hasSelection()) { setClipboardText(f.selected()); changed = f.insert(L""); } break;
        case 'V': if (ctrl) changed = f.insert(clipboardText()); break;
    }
    if (changed && phase == Phase::Rename) replan();
}
static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    if (closing && (message == WM_COMMAND || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP || message == WM_KEYDOWN || message == WM_CHAR || message == WM_DROPFILES)) {
        if (message == WM_DROPFILES) DragFinish((HDROP)a);
        return 0;
    }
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
            available = actions::arrange(actions::availableActions(kinds, !actionslaunch::tarExe().empty(), actionslaunch::mediaAvailable()), [](const actions::Action& a) { return actions::pinFrom(ini(configPath.c_str(), L"actions", a.id, L"normal")); });
            phase = Phase::Choose;
            selection = 0;
            refreshTitle();
            InvalidateRect(w, nullptr, FALSE);
            // --convert runs on any picture list (a file that is not a picture fails visibly on its own); --action compress / resize opens its page
            if (autoAction) {
                auto first = autoAction;
                autoAction = nullptr; // once: files dropped later do not start it again
                choose(first);
            }
            refreshTitle();
            return 0;
        }
        case WM_DROPFILES: {
            HDROP drop = (HDROP)a;
            std::vector<std::wstring> dropped;
            for (UINT i = 0, n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
                std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1, L' ');
                path.resize(DragQueryFileW(drop, i, path.data(), (UINT)path.size()));
                dropped.push_back(path);
            }
            DragFinish(drop);
            if (dropped.empty() || phase == Phase::Loading || phase == Phase::Running) return 0;
            stopEstimate();
            appendJobs = phase != Phase::Finished; // after a finished run the dropped files start a new list
            if (!appendJobs) {
                std::lock_guard<std::mutex> guard(lock);
                jobs.clear();
            }
            listFromArgs = dropped;
            phase = Phase::Loading;
            if (loader.joinable()) loader.join();
            try {
                loader = std::thread(loaderMain);
            } catch (...) { phase = Phase::Choose; }
            refreshTitle();
            InvalidateRect(w, nullptr, FALSE);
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
            recordHistory();
            refreshTitle();
            InvalidateRect(w, nullptr, FALSE);
            if (closeWhenDone) startClose();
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
                hoverAmounts[id];
                wake();
                if (phase == Phase::Choose && id >= IdAction && id < IdPreset && id - IdAction < (int)available.size()) selection = id - IdAction; // one highlight: the pointer takes the keyboard selection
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
        case WM_CAPTURECHANGED: press.up(); wake(); return 0;
        case WM_MOUSEWHEEL:
            if (phase == Phase::Running || phase == Phase::Finished || phase == Phase::History) {
                scroll -= GET_WHEEL_DELTA_WPARAM(a) * px(46) / WHEEL_DELTA;
                scroll = std::max(0, scroll);
                InvalidateRect(w, nullptr, FALSE);
            } else if (phase == Phase::Choose) {
                chooseScroll = std::max(0, chooseScroll - GET_WHEEL_DELTA_WPARAM(a) * px(44) / WHEEL_DELTA);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_CHAR:
            if ((phase == Phase::Rename || phase == Phase::Pages) && a >= 32 && a != 127 && fields[focus].insert(std::wstring(1, (wchar_t)a))) {
                if (phase == Phase::Rename) replan();
                refreshTitle();
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN:
            if (a == VK_ESCAPE && phase == Phase::History) activate(IdBack);
            else if (a == VK_ESCAPE && phase != Phase::Running) startClose();
            else if (phase == Phase::Rename || phase == Phase::Pages) {
                renameKey((UINT)a);
                refreshTitle();
                InvalidateRect(w, nullptr, FALSE);
            }
            else if (phase == Phase::Choose && !available.empty()) {
                if (a == VK_DOWN) selection = std::min(selection + 1, (int)available.size() - 1);
                else if (a == VK_UP) selection = std::max(selection - 1, 0);
                else if (a == VK_RETURN) choose(available[selection]);
                revealSelection = a == VK_DOWN || a == VK_UP;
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
                startClose();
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
            else if (!wcscmp(args[i], L"--hwnd") && i + 1 < argc) explorerTop = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
            else if (!wcscmp(args[i], L"--focus") && i + 1 < argc) explorerFocus = (HWND)(UINT_PTR)_wcstoui64(args[++i], nullptr, 10);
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
    window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_ACCEPTFILES, ActionsClass, tr::pick(L"Shellarchy Actions", L"Shellarchy — действия"), WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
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
    float textRoom = std::max(1.f, ui::font::Percent / 100.f);
    int width = std::min<int>(px((int)std::ceil(480 * textRoom)), (int)(mi.rcWork.right - mi.rcWork.left) - px(24));
    int height = std::min<int>(px((int)std::ceil(540 * textRoom)), (int)(mi.rcWork.bottom - mi.rcWork.top) - px(24));
    SetWindowPos(window, HWND_TOPMOST, mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - width) / 2, mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - height) / 2, width, height, SWP_NOACTIVATE);
    refreshTitle();
    GetWindowRect(window, &popupRest);
    SetLayeredWindowAttributes(window, 0, ui::reducedMotion() ? 255 : 0, LWA_ALPHA);
    ShowWindow(window, SW_SHOW);
    wake();
    SetForegroundWindow(window);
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

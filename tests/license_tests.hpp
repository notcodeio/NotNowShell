#pragma once
// Unit checks for store_license.hpp: Store licence -> what NotNow does, with a fake licence provider (no Store needed).
#include "../src/store_license.hpp"
#include <vector>

template <class Check> void runLicenseTests(Check check) {
    using namespace license;
    const long long now = 133000000000000000LL;
    // StoreAppLicense -> state
    check(fromStore(true, false, true, 0, 0, now).state == State::Full, "licence: active and not a trial is the full licence");
    auto trial = fromStore(true, true, true, 3 * Day - 1000, 0, now);
    check(trial.state == State::Trial && trial.days == 3, "licence: a running trial counts whole days left, rounded up");
    check(fromStore(true, true, true, 0, now + 2 * Day, now).days == 2, "licence: no TrialTimeRemaining falls back to the expiration date");
    check(fromStore(true, true, true, 0, 0, now).days == 1, "licence: a running trial never shows 0 days");
    check(fromStore(false, true, true, 0, 0, now).state == State::Expired, "licence: an inactive trial has expired");
    check(fromStore(false, false, true, 0, 0, now).state == State::Expired, "licence: an inactive licence with a SKU is not licensed");
    auto none = fromStore(false, false, false, 0, 0, now);
    check(none.state == State::Unknown && !none.note.empty(), "licence: inactive without a SKU is no answer: fail open, with a reason for the log");
    // state -> action
    check(decide(Info{State::Full}) == Action::Nothing, "licence: a full licence does nothing");
    check(decide(Info{State::Trial, 5}) == Action::TrialLine, "licence: a running trial shows the About line");
    check(decide(Info{State::Expired}) == Action::Ended, "licence: an expired trial shows the trial-ended window");
    check(decide(Info{}) == Action::Nothing, "licence: an unknown licence (error, no Store, no network) runs normally");
    // the test fake
    Info f;
    check(parseFake(L"expired", f) && f.state == State::Expired, "licence fake: expired");
    check(parseFake(L"trial:3", f) && f.state == State::Trial && f.days == 3, "licence fake: trial:3");
    check(parseFake(L"full", f) && f.state == State::Full, "licence fake: full");
    check(!parseFake(L"trial:0", f) && !parseFake(L"free", f) && !parseFake(L"", f), "licence fake: anything else is ignored");
    check(stricter(Info{State::Expired}, Info{State::Full}).state == State::Expired, "licence fake: it never lifts an expired licence");
    check(stricter(Info{State::Trial, 2}, Info{State::Full}).state == State::Trial, "licence fake: it never turns a trial into a full licence");
    check(stricter(Info{State::Full}, Info{State::Expired}).state == State::Expired, "licence fake: it can show the expired window");
    check(stricter(Info{State::Trial, 2}, Info{State::Trial, 6}).days == 2 && stricter(Info{State::Trial, 6}, Info{State::Trial, 2}).days == 2,
          "licence fake: of two trials the shorter one");
    check(stricter(Info{}, Info{State::Trial, 3}).state == State::Trial, "licence fake: without a Store it shows the trial line");
    // the window property
    for (auto i : {Info{State::Full}, Info{State::Expired}, Info{State::Trial, 1}, Info{State::Trial, 7}, Info{}}) {
        auto back = decode(encode(i));
        check(back.state == i.state && back.days == i.days, "licence: the controller property keeps state and days");
    }
    check(encode(Info{}) == 0, "licence: nothing known is property 0 (no About line)");
    // the trial-ended flow with a fake provider
    struct Fake : Provider {
        std::vector<Info> reads;
        std::vector<int> purchases;
        int readCount = 0, purchaseCount = 0, pages = 0;
        Info read() override { return readCount < (int)reads.size() ? reads[readCount++] : Info{State::Expired}; }
        int purchase() override { return purchaseCount < (int)purchases.size() ? purchases[purchaseCount++] : 2; }
        void openPage() override { ++pages; }
    };
    {
        Fake p;
        int asked = 0;
        check(trialEnded(p, [&] { ++asked; return false; }) == Next::Quit && asked == 1 && p.purchaseCount == 0, "trial ended: Exit quits, nothing bought");
    }
    {
        Fake p;
        p.purchases = {0};
        check(trialEnded(p, [] { return true; }) == Next::Resume && p.purchaseCount == 1, "trial ended: a successful purchase goes on");
    }
    {
        Fake p;
        p.purchases = {1};
        check(trialEnded(p, [] { return true; }) == Next::Resume, "trial ended: already bought goes on");
    }
    {
        Fake p;
        p.purchases = {2};
        p.reads = {Info{State::Expired}};
        int asked = 0;
        check(trialEnded(p, [&] { return ++asked == 1; }) == Next::Quit && asked == 2 && p.pages == 0,
              "trial ended: a cancelled purchase shows the window again; Exit then quits");
    }
    {
        Fake p;
        p.purchases = {-1};
        p.reads = {Info{State::Full}};
        int asked = 0;
        check(trialEnded(p, [&] { ++asked; return true; }) == Next::Resume && p.pages == 1 && asked == 1,
              "trial ended: no Store purchase from here opens the product page, a licence bought there goes on");
    }
    {
        Fake p;
        p.purchases = {3};
        p.reads = {Info{}};
        check(trialEnded(p, [] { return true; }) == Next::Resume, "trial ended: a licence that turns unknown fails open");
    }
    {
        check(query().state == State::Trial || query().state == State::Expired || query().state == State::Full,
              "trial: query evaluates valid local state");
        check(buyUrl().find(L"https://t.me/") != std::wstring::npos, "trial: buyUrl returns default telegram link");
    }
}

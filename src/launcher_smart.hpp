#pragma once
// The "smart line" of the launcher beyond launcher_query.hpp: percentages ("15% of 2400", "2400 + 15%"), dates in words
// ("in 3 days", "через 2 недели", "tomorrow"), an emoji search ("emoji heart", "эмодзи сердце") and quick notes ("note buy milk").
// No Win32 calls except the wide-string helpers, so everything here is unit-tested; the clock is passed in.
#include "launcher_query.hpp"
#include <algorithm>
namespace lq {
// ---- Calendar ---------------------------------------------------------------------------------------------------------------
struct Civil {
    int year = 1970, month = 1, day = 1, hour = 0, minute = 0;
};
inline long long daysFromCivil(int y, int m, int d) { // days since 1970-01-01 (proleptic Gregorian)
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400;
    long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
inline Civil civilFromDays(long long z, int hour = 0, int minute = 0) {
    z += 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    long long doe = z - era * 146097;
    long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = yoe + era * 400;
    long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long long mp = (5 * doy + 2) / 153;
    int d = (int)(doy - (153 * mp + 2) / 5 + 1);
    int m = (int)(mp < 10 ? mp + 3 : mp - 9);
    return {(int)(y + (m <= 2)), m, d, hour, minute};
}
inline int daysInMonth(int y, int m) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return m == 2 && leap ? 29 : days[m - 1];
}
inline int weekday(const Civil& c) { return (int)(((daysFromCivil(c.year, c.month, c.day) + 4) % 7 + 7) % 7); } // 0 = Sunday
// `unit`: 'n' minutes, 'h' hours, 'd' days, 'w' weeks, 'm' months (the day is kept, or the end of a shorter month), 'y' years.
inline Civil shifted(Civil c, long long amount, char unit) {
    if (unit == 'm' || unit == 'y') {
        long long months = (unit == 'y' ? amount * 12 : amount) + c.year * 12LL + (c.month - 1);
        c.year = (int)(months >= 0 ? months / 12 : -((-months + 11) / 12));
        c.month = (int)(months - c.year * 12LL) + 1;
        c.day = std::min(c.day, daysInMonth(c.year, c.month));
        return c;
    }
    long long minutes = daysFromCivil(c.year, c.month, c.day) * 1440 + c.hour * 60 + c.minute;
    minutes += unit == 'n' ? amount : unit == 'h' ? amount * 60 : unit == 'w' ? amount * 7 * 1440 : amount * 1440;
    long long days = minutes >= 0 ? minutes / 1440 : -((-minutes + 1439) / 1440);
    long long rest = minutes - days * 1440;
    return civilFromDays(days, (int)(rest / 60), (int)(rest % 60));
}
inline std::wstring describe(const Civil& c, bool russian, bool withTime) {
    static const wchar_t* ruDay[] = {L"воскресенье", L"понедельник", L"вторник", L"среда", L"четверг", L"пятница", L"суббота"};
    static const wchar_t* enDay[] = {L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"};
    static const wchar_t* ruMonth[] = {L"января", L"февраля", L"марта", L"апреля", L"мая", L"июня", L"июля", L"августа", L"сентября", L"октября", L"ноября", L"декабря"};
    static const wchar_t* enMonth[] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"};
    wchar_t time[16] = L"";
    if (withTime) swprintf(time, 16, L"%02d:%02d, ", c.hour, c.minute);
    std::wstring out = time;
    if (russian) out += std::wstring(ruDay[weekday(c)]) + L", " + std::to_wstring(c.day) + L" " + ruMonth[c.month - 1] + L" " + std::to_wstring(c.year);
    else out += std::wstring(enDay[weekday(c)]) + L", " + enMonth[c.month - 1] + L" " + std::to_wstring(c.day) + L", " + std::to_wstring(c.year);
    return out;
}
// ---- Text helpers -----------------------------------------------------------------------------------------------------------
inline std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size()); // towlower leaves Cyrillic alone in the C locale
    return s;
}
inline std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) ++a;
    while (b > a && iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}
inline std::vector<std::wstring> words(const std::wstring& s) {
    std::vector<std::wstring> list;
    std::wstring w;
    for (wchar_t c : s) {
        if (iswspace(c)) { if (!w.empty()) list.push_back(std::move(w)), w.clear(); }
        else w += c;
    }
    if (!w.empty()) list.push_back(w);
    return list;
}
inline bool startsWith(const std::wstring& s, const wchar_t* prefix) { return s.rfind(prefix, 0) == 0; }
inline bool plainNumber(const std::wstring& text, double& value) { // "2400", "12,5", "-3": nothing else
    auto t = trim(text);
    if (t.empty()) return false;
    for (auto& c : t) if (c == L',') c = L'.';
    wchar_t* end = nullptr;
    value = wcstod(t.c_str(), &end);
    return end && !*end && std::isfinite(value);
}
inline bool anyNumber(const std::wstring& text, double& value) { // a number or a calculator expression
    return plainNumber(text, value) || Calculator::evaluate(text, value);
}
// ---- Percentages ------------------------------------------------------------------------------------------------------------
// "15% of 2400" / "15% от 2400" -> 360;  "2400 + 15%" -> 2760;  "2400 - 15%" -> 2040;  "2400 * 15%" -> 360.
inline bool percent(const std::wstring& raw, std::wstring& out) {
    auto t = trim(lower(raw));
    auto cut = t.find(L'%');
    if (cut == std::wstring::npos) return false;
    double p = 0, base = 0;
    auto rest = trim(t.substr(cut + 1));
    if (!rest.empty()) { // "<p>% of|от <base>"
        for (const wchar_t* word : {L"of ", L"от "})
            if (startsWith(rest, word)) {
                if (plainNumber(t.substr(0, cut), p) && anyNumber(rest.substr(3), base)) {
                    out = formatNumber(base * p / 100);
                    return true;
                }
                return false;
            }
        return false;
    }
    // "<base> <op> <p>%": the percentage is the last number, the operator in front of it
    size_t at = cut;
    while (at > 0 && (iswdigit(t[at - 1]) || t[at - 1] == L'.' || t[at - 1] == L',')) --at;
    if (at == cut || !plainNumber(t.substr(at, cut - at), p)) return false;
    auto head = trim(t.substr(0, at));
    if (head.size() < 2) return false;
    wchar_t op = head.back();
    if (op != L'+' && op != L'-' && op != L'*' && op != L'×') return false;
    if (!anyNumber(head.substr(0, head.size() - 1), base)) return false;
    double value = op == L'+' ? base * (1 + p / 100) : op == L'-' ? base * (1 - p / 100) : base * p / 100;
    out = formatNumber(value);
    return true;
}
// ---- Dates ------------------------------------------------------------------------------------------------------------------
inline char unitOf(const std::wstring& w) { // 'n','h','d','w','m','y' or 0
    auto has = [&](const wchar_t* p) { return startsWith(w, p); };
    if (has(L"мин") || has(L"min")) return 'n';
    if (has(L"час") || has(L"hour") || w == L"h" || w == L"hr" || w == L"hrs" || w == L"ч") return 'h';
    if (has(L"дн") || has(L"ден") || has(L"day") || w == L"d" || w == L"д") return 'd';
    if (has(L"недел") || has(L"week") || w == L"w") return 'w';
    if (has(L"месяц") || has(L"month")) return 'm';
    if (has(L"год") || has(L"лет") || has(L"year")) return 'y';
    return 0;
}
// "in 3 days", "3 days ago", "через 2 недели", "5 дней назад", "tomorrow", "вчера", "today", "сегодня"
inline bool whenIs(const std::wstring& raw, const Civil& now, bool russian, std::wstring& out) {
    auto w = words(lower(trim(raw)));
    if (w.empty() || w.size() > 4) return false;
    Civil result = now;
    char unit = 'd';
    if (w.size() == 1) {
        if (w[0] == L"завтра" || w[0] == L"tomorrow") result = shifted(now, 1, 'd');
        else if (w[0] == L"вчера" || w[0] == L"yesterday") result = shifted(now, -1, 'd');
        else if (w[0] == L"сегодня" || w[0] == L"today") result = now;
        else if (w[0] == L"послезавтра") result = shifted(now, 2, 'd');
        else return false;
    } else if (w.size() == 3 && (w[0] == L"через" || w[0] == L"in")) {
        double n;
        if (!plainNumber(w[1], n) || n != std::floor(n) || std::fabs(n) > 100000 || !(unit = unitOf(w[2]))) return false;
        result = shifted(now, (long long)n, unit);
    } else if (w.size() == 3 && (w[2] == L"назад" || w[2] == L"ago")) {
        double n;
        if (!plainNumber(w[0], n) || n != std::floor(n) || std::fabs(n) > 100000 || !(unit = unitOf(w[1]))) return false;
        result = shifted(now, -(long long)n, unit);
    } else
        return false;
    out = describe(result, russian, unit == 'n' || unit == 'h');
    return true;
}
// ---- Emoji ------------------------------------------------------------------------------------------------------------------
struct Emoji {
    const wchar_t* glyph;
    const wchar_t* keys; // lower case words, English and Russian
};
inline const std::vector<Emoji>& emojiTable() {
    static const std::vector<Emoji> table = {
        {L"😀", L"smile grin happy улыбка радость"}, {L"😂", L"laugh joy tears смех слёзы ржу"}, {L"🙂", L"slight smile улыбаюсь"},
        {L"😉", L"wink подмигивание"}, {L"😍", L"love heart eyes влюблён глаза"}, {L"😘", L"kiss поцелуй"}, {L"😎", L"cool sunglasses круто очки"},
        {L"🤔", L"think thinking hmm думаю"}, {L"😐", L"neutral нейтральный"}, {L"😢", L"cry sad плачу грусть"}, {L"😭", L"sob cry loud рыдаю"},
        {L"😡", L"angry mad злой гнев"}, {L"😱", L"scream shock ужас крик"}, {L"😴", L"sleep sleepy сон сплю"}, {L"🤯", L"mind blown взрыв мозга"},
        {L"🥳", L"party celebrate праздник вечеринка"}, {L"🤝", L"handshake deal рукопожатие сделка"}, {L"👍", L"thumbs up like yes ok лайк да класс"},
        {L"👎", L"thumbs down dislike no дизлайк нет"}, {L"👏", L"clap applause аплодисменты хлопок"}, {L"🙏", L"pray thanks please спасибо пожалуйста молитва"},
        {L"💪", L"muscle strong сила мышцы"}, {L"👋", L"wave hello hi привет рука"}, {L"✌️", L"victory peace мир победа"}, {L"👌", L"ok okay хорошо"},
        {L"❤️", L"heart love red сердце любовь красное"}, {L"💔", L"broken heart разбитое сердце"}, {L"💙", L"blue heart синее сердце"},
        {L"💚", L"green heart зелёное сердце"}, {L"💜", L"purple heart фиолетовое сердце"}, {L"🔥", L"fire hot flame огонь жарко"},
        {L"✨", L"sparkles stars magic искры магия"}, {L"⭐", L"star звезда"}, {L"🌟", L"glowing star сияющая звезда"}, {L"💯", L"hundred 100 сто"},
        {L"✅", L"check done tick галочка готово"}, {L"❌", L"cross no x крестик нет"}, {L"⚠️", L"warning caution внимание предупреждение"},
        {L"❓", L"question вопрос"}, {L"❗", L"exclamation восклицание"}, {L"🎉", L"tada party congratulations ура поздравляю"},
        {L"🎁", L"gift present подарок"}, {L"🎂", L"cake birthday торт день рождения"}, {L"🍕", L"pizza пицца"}, {L"🍔", L"burger бургер"},
        {L"🍺", L"beer пиво"}, {L"☕", L"coffee кофе"}, {L"🍎", L"apple яблоко"}, {L"🍌", L"banana банан"}, {L"🍪", L"cookie печенье"},
        {L"🐶", L"dog собака пёс"}, {L"🐱", L"cat кот кошка"}, {L"🦊", L"fox лиса"}, {L"🐻", L"bear медведь"}, {L"🦄", L"unicorn единорог"},
        {L"🌞", L"sun солнце"}, {L"🌙", L"moon луна"}, {L"🌈", L"rainbow радуга"}, {L"☔", L"rain umbrella дождь зонт"}, {L"❄️", L"snow snowflake снег снежинка"},
        {L"🌍", L"earth world земля мир планета"}, {L"🚀", L"rocket space ракета космос"}, {L"🚗", L"car машина авто"}, {L"✈️", L"plane airplane самолёт"},
        {L"🏠", L"home house дом"}, {L"💼", L"briefcase work портфель работа"}, {L"💻", L"laptop computer ноутбук компьютер"}, {L"⌨️", L"keyboard клавиатура"},
        {L"🖱️", L"mouse мышь"}, {L"📱", L"phone mobile телефон"}, {L"📷", L"camera photo камера фото"}, {L"🎮", L"game controller gamepad игра геймпад"},
        {L"🎧", L"headphones music наушники музыка"}, {L"🎵", L"music note музыка нота"}, {L"📚", L"books книги"}, {L"📝", L"memo note write заметка писать"},
        {L"📌", L"pin закрепить кнопка"}, {L"📎", L"paperclip скрепка"}, {L"🔒", L"lock замок закрыто"}, {L"🔑", L"key ключ"}, {L"💡", L"idea bulb лампочка идея"},
        {L"🔔", L"bell notification колокол уведомление"}, {L"⏰", L"alarm clock будильник часы"}, {L"⌛", L"hourglass time песочные часы время"},
        {L"💰", L"money bag деньги мешок"}, {L"💵", L"dollar cash доллар наличные"}, {L"💎", L"diamond gem алмаз бриллиант"}, {L"🏆", L"trophy cup кубок победа"},
        {L"⚽", L"soccer football футбол мяч"}, {L"🎯", L"target dart цель дартс"}, {L"🧠", L"brain мозг"}, {L"👀", L"eyes look глаза смотрю"},
        {L"💀", L"skull dead череп"}, {L"👻", L"ghost привидение призрак"}, {L"🤖", L"robot бот робот"}, {L"👽", L"alien инопланетянин"},
        {L"➡️", L"right arrow стрелка вправо"}, {L"⬅️", L"left arrow стрелка влево"}, {L"⬆️", L"up arrow стрелка вверх"}, {L"⬇️", L"down arrow стрелка вниз"},
        {L"✔️", L"tick check mark галка"}, {L"➕", L"plus плюс"}, {L"➖", L"minus минус"}, {L"™", L"trademark tm товарный знак"}, {L"©", L"copyright авторское право"},
        {L"€", L"euro евро"}, {L"₽", L"ruble рубль"}, {L"°", L"degree градус"}, {L"→", L"arrow стрелка"}, {L"≈", L"approx примерно"}, {L"≠", L"not equal не равно"},
        {L"∞", L"infinity бесконечность"}, {L"…", L"ellipsis многоточие"}, {L"—", L"dash em тире"}, {L"«»", L"quotes guillemets кавычки ёлочки"}};
    return table;
}
// "emoji heart", "эмодзи сердце", ":smile": at most `limit` glyphs whose keys start with every word of the query.
inline bool emojiQuery(const std::wstring& raw, std::wstring& query) {
    auto t = trim(lower(raw));
    for (const wchar_t* prefix : {L"emoji ", L"эмодзи ", L"смайл ", L"смайлик "})
        if (startsWith(t, prefix)) { query = trim(t.substr(wcslen(prefix))); return !query.empty(); }
    if (t.size() >= 3 && t[0] == L':' && iswalpha(t[1])) { query = trim(t.substr(1)); return !query.empty(); }
    return false;
}
inline std::vector<const Emoji*> emojiFind(const std::wstring& query, size_t limit = 6) {
    std::vector<const Emoji*> found;
    auto wanted = words(query);
    for (auto& e : emojiTable()) {
        auto keys = words(e.keys);
        bool all = !wanted.empty();
        for (auto& w : wanted) {
            bool hit = false;
            for (auto& k : keys) hit = hit || startsWith(k, w.c_str());
            all = all && hit;
        }
        if (all) found.push_back(&e);
        if (found.size() >= limit) break;
    }
    return found;
}
// ---- Notes ------------------------------------------------------------------------------------------------------------------
// "note buy milk" / "заметка купить молоко" -> the text; "notes" / "заметки" alone opens the file.
inline bool noteText(const std::wstring& raw, std::wstring& text) {
    auto t = trim(raw);
    auto low = lower(t);
    for (const wchar_t* prefix : {L"note ", L"заметка ", L"заметку ", L"заметки "})
        if (startsWith(low, prefix)) { text = trim(t.substr(wcslen(prefix))); return !text.empty(); }
    return false;
}
inline bool notesOpen(const std::wstring& raw) {
    auto low = lower(trim(raw));
    return low == L"notes" || low == L"заметки";
}
inline std::wstring noteLine(const Civil& c, const std::wstring& text) {
    wchar_t stamp[40];
    swprintf(stamp, 40, L"[%04d-%02d-%02d %02d:%02d] ", c.year, c.month, c.day, c.hour, c.minute);
    return stamp + text + L"\r\n";
}
} // namespace lq

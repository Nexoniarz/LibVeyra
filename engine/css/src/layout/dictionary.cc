/* See dictionary.h */
#include "dictionary.h"

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace veyra::css {

namespace {

struct DictInfo {
    const char *data;
    size_t size;
    uint32_t base;
    int words, longest;
};

#include "dictionaries.gen.inc"
#include "hyphenation.gen.inc"

enum class Script : uint8_t { None, Thai, Lao, Khmer, Myanmar };

Script script_of(uint32_t c)
{
    if (c >= 0x0E00 && c <= 0x0E7F) return Script::Thai;
    if (c >= 0x0E80 && c <= 0x0EFF) return Script::Lao;
    if ((c >= 0x1780 && c <= 0x17FF) || (c >= 0x19E0 && c <= 0x19FF)) return Script::Khmer;
    if ((c >= 0x1000 && c <= 0x109F) || (c >= 0xA9E0 && c <= 0xA9FF) || (c >= 0xAA60 && c <= 0xAA7F)) return Script::Myanmar;
    return Script::None;
}

/* combining and spacing marks of these scripts: they never start a word */
bool mark(uint32_t c)
{
    if (c == 0x0E31 || (c >= 0x0E34 && c <= 0x0E3A) || (c >= 0x0E47 && c <= 0x0E4E)) return true;
    if (c == 0x0EB1 || (c >= 0x0EB4 && c <= 0x0EBC) || (c >= 0x0EC8 && c <= 0x0ECE)) return true;
    if ((c >= 0x17B4 && c <= 0x17D3) || c == 0x17DD) return true;
    if ((c >= 0x102B && c <= 0x103E) || (c >= 0x1056 && c <= 0x1059) || (c >= 0x105E && c <= 0x1060) ||
        (c >= 0x1062 && c <= 0x1064) || (c >= 0x1067 && c <= 0x106D) || (c >= 0x1071 && c <= 0x1074) ||
        (c >= 0x1082 && c <= 0x108D) || c == 0x108F || (c >= 0x109A && c <= 0x109D))
        return true;
    return false;
}

/* a decoded word list: the words' characters back to back, and where each starts (sorted) */
struct WordList {
    std::u32string chars;
    std::vector<uint32_t> start; /* words.size() + 1 entries */
    int longest = 0;
    std::u32string_view word(size_t i) const { return std::u32string_view(chars).substr(start[i], start[i + 1] - start[i]); }
    size_t size() const { return start.empty() ? 0 : start.size() - 1; }
    bool contains(std::u32string_view w) const
    {
        size_t lo = 0, hi = size();
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            std::u32string_view m = word(mid);
            if (m < w) lo = mid + 1;
            else hi = mid;
        }
        return lo < size() && word(lo) == w;
    }
};

const WordList *list_for(Script s)
{
    static std::mutex mu;
    static std::map<Script, std::unique_ptr<WordList>> lists;
    const DictInfo *info = s == Script::Thai ? &kDictInfo_thai : s == Script::Lao ? &kDictInfo_lao
                         : s == Script::Khmer ? &kDictInfo_khmer : s == Script::Myanmar ? &kDictInfo_myanmar : nullptr;
    if (!info) return nullptr;
    std::lock_guard<std::mutex> lock(mu);
    auto &slot = lists[s];
    if (slot) return slot.get();
    auto wl = std::make_unique<WordList>();
    wl->longest = info->longest;
    wl->start.reserve(size_t(info->words) + 1);
    std::u32string prev;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(info->data), *end = p + info->size;
    while (p + 2 <= end) {
        size_t shared = *p++, count = *p++;
        std::u32string w = prev.substr(0, shared);
        for (size_t k = 0; k < count && p < end; k++) {
            if (*p == 0xFF && p + 4 <= end) { w += char32_t(p[1] << 16 | p[2] << 8 | p[3]); p += 4; }
            else w += char32_t(info->base + *p++);
        }
        wl->start.push_back(uint32_t(wl->chars.size()));
        wl->chars += w;
        prev = std::move(w);
    }
    wl->start.push_back(uint32_t(wl->chars.size()));
    slot = std::move(wl);
    return slot.get();
}

/* ---- hyphenation ---- */

struct Patterns {
    std::unordered_map<std::u32string, std::vector<uint8_t>> table; /* letters -> the digits between them */
    std::unordered_map<std::u32string, std::vector<size_t>> exceptions;
    size_t longest = 0;
    int left = 2, right = 3;
};

std::u32string decode(std::string_view s)
{
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = c;
        size_t len = 1;
        if (c >= 0xF0 && i + 3 < s.size() + 0) { cp = (c & 7u) << 18 | (s[i + 1] & 0x3Fu) << 12 | (s[i + 2] & 0x3Fu) << 6 | (s[i + 3] & 0x3Fu); len = 4; }
        else if (c >= 0xE0 && i + 2 < s.size()) { cp = (c & 15u) << 12 | (s[i + 1] & 0x3Fu) << 6 | (s[i + 2] & 0x3Fu); len = 3; }
        else if (c >= 0xC0 && i + 1 < s.size()) { cp = (c & 31u) << 6 | (s[i + 1] & 0x3Fu); len = 2; }
        out += char32_t(cp);
        i += len;
    }
    return out;
}

std::string lower(std::string_view s)
{
    std::string r(s);
    for (char &c : r) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return r;
}

std::shared_ptr<Patterns> build(std::string_view patterns, std::string_view exceptions, int left, int right)
{
    auto p = std::make_shared<Patterns>();
    p->left = left;
    p->right = right;
    auto each = [](std::string_view s, auto &&fn) {
        size_t i = 0;
        while (i < s.size()) {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) i++;
            size_t st = i;
            while (i < s.size() && !(s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) i++;
            if (i > st) fn(s.substr(st, i - st));
        }
    };
    each(patterns, [&](std::string_view tok) {
        std::u32string cps = decode(tok), letters;
        std::vector<uint8_t> digits(1, 0);
        for (char32_t c : cps) {
            if (c >= '0' && c <= '9') digits.back() = uint8_t(c - '0');
            else { letters += c; digits.push_back(0); }
        }
        p->longest = std::max(p->longest, letters.size());
        p->table[letters] = std::move(digits);
    });
    each(exceptions, [&](std::string_view tok) {
        std::u32string cps = decode(tok), letters;
        std::vector<size_t> at;
        for (char32_t c : cps) {
            if (c == '-') at.push_back(letters.size());
            else letters += c;
        }
        p->exceptions[letters] = std::move(at);
    });
    return p;
}

struct Registry {
    std::mutex mu;
    std::map<std::string, std::shared_ptr<Patterns>> langs;
};
Registry &registry() { static Registry r; return r; }

std::shared_ptr<Patterns> patterns_for(std::string_view lang)
{
    Registry &r = registry();
    std::lock_guard<std::mutex> lock(r.mu);
    if (!r.langs.count("en-us")) r.langs["en-us"] = build(kHyphenEnUsPatterns, kHyphenEnUsExceptions, 2, 3);
    std::string tag = lower(lang);
    for (;;) {
        if (auto it = r.langs.find(tag); it != r.langs.end()) return it->second;
        if (tag == "en") return r.langs["en-us"];
        size_t dash = tag.rfind('-');
        if (dash == std::string::npos) return nullptr;
        tag.resize(dash);
    }
}

} // namespace

int dictionary_script(uint32_t cp) { return int(script_of(cp)); }

bool dictionary_breaks(const uint32_t *cps, size_t n, std::vector<bool> &starts)
{
    starts.assign(n, false);
    if (!n) return false;
    const WordList *wl = list_for(script_of(cps[0]));
    if (!wl) return false;
    /* best[i]: the cheapest split of cps[i..n): (characters in no word, words), and the first step */
    struct Cost { size_t unknown = SIZE_MAX, words = SIZE_MAX; size_t next = 0; bool word = false; };
    std::vector<Cost> best(n + 1);
    best[n] = { 0, 0, n, false };
    std::u32string probe;
    for (size_t i = n; i-- > 0;) {
        if (mark(cps[i])) { best[i] = { SIZE_MAX, SIZE_MAX, i + 1, false }; } /* no word starts on a mark */
        /* an unknown character, with the marks after it */
        size_t j = i + 1;
        while (j < n && mark(cps[j])) j++;
        auto better = [&](size_t u, size_t w) { return u < best[i].unknown || (u == best[i].unknown && w < best[i].words); };
        if (!mark(cps[i]) && best[j].unknown != SIZE_MAX) {
            size_t u = best[j].unknown + (j - i), w = best[j].words + 1;
            if (better(u, w)) best[i] = { u, w, j, false };
        }
        if (mark(cps[i])) continue;
        probe.clear();
        for (size_t len = 1; len <= size_t(wl->longest) && i + len <= n; len++) {
            probe += char32_t(cps[i + len - 1]);
            size_t e = i + len;
            if (e < n && mark(cps[e])) continue; /* a word does not end before a mark */
            if (best[e].unknown == SIZE_MAX || !wl->contains(probe)) continue;
            size_t u = best[e].unknown, w = best[e].words + 1;
            if (better(u, w)) best[i] = { u, w, e, true };
        }
    }
    /* walk the best split; runs of unknown characters stay together */
    bool prev_unknown = false;
    for (size_t i = 0; i < n;) {
        const Cost &c = best[i];
        if (c.unknown == SIZE_MAX) break;
        if (i > 0 && !(prev_unknown && !c.word)) starts[i] = true;
        prev_unknown = !c.word;
        i = c.next;
    }
    return true;
}

void add_hyphenation_patterns(std::string_view lang, std::string_view patterns, std::string_view exceptions, int left_min,
                              int right_min)
{
    auto p = build(patterns, exceptions, left_min, right_min);
    Registry &r = registry();
    std::lock_guard<std::mutex> lock(r.mu);
    r.langs[lower(lang)] = std::move(p);
}

bool can_hyphenate(std::string_view lang) { return !lang.empty() && patterns_for(lang) != nullptr; }

std::vector<size_t> hyphenation_points(const std::u32string &word, std::string_view lang)
{
    std::vector<size_t> out;
    std::shared_ptr<Patterns> p = lang.empty() ? nullptr : patterns_for(lang);
    if (!p || word.size() < size_t(p->left + p->right)) return out;
    if (auto it = p->exceptions.find(word); it != p->exceptions.end()) return it->second;
    std::u32string w = U"." + word + U".";
    std::vector<uint8_t> v(w.size() + 1, 0);
    std::u32string key;
    for (size_t i = 0; i < w.size(); i++)
        for (size_t len = 1; len <= p->longest && i + len <= w.size(); len++) {
            key.assign(w, i, len);
            auto it = p->table.find(key);
            if (it == p->table.end()) continue;
            for (size_t k = 0; k < it->second.size(); k++) v[i + k] = std::max(v[i + k], it->second[k]);
        }
    /* v[k + 1] is the value between word[k - 1] and word[k] (the leading dot shifts by one) */
    for (size_t k = size_t(p->left); k + size_t(p->right) <= word.size(); k++)
        if (v[k + 1] % 2) out.push_back(k);
    return out;
}

} // namespace veyra::css

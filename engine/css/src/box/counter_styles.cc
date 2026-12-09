/* Counter styles: see counter_styles.h */
#include "counter_styles.h"

#include "../parser/rule.h"
#include "../parser/tokenizer.h"

#include <algorithm>
#include <memory>

namespace aperture::css {

extern const std::string_view ua_counter_styles_css; /* box/counter_styles.css, embedded */

namespace {

enum Given : uint32_t {
    kSystem = 1, kSymbols = 2, kAdditive = 4, kNegative = 8, kPrefix = 16, kSuffix = 32, kRange = 64, kPad = 128,
    kFallback = 256,
};

std::string lower(std::string_view s)
{
    std::string out(s);
    for (char &c : out)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return out;
}

/* the names the spec's predefined styles are found by ignoring case (css-counter-styles-3 3) */
bool predefined_name(std::string_view n)
{
    static const char *const kNames[] = {
        "decimal", "decimal-leading-zero", "arabic-indic", "armenian", "upper-armenian", "lower-armenian",
        "bengali", "cambodian", "khmer", "cjk-decimal", "devanagari", "georgian", "gujarati", "gurmukhi", "hebrew",
        "kannada", "lao", "malayalam", "mongolian", "myanmar", "oriya", "persian", "lower-roman", "upper-roman",
        "tamil", "telugu", "thai", "tibetan", "lower-alpha", "lower-latin", "upper-alpha", "upper-latin",
        "lower-greek", "hiragana", "hiragana-iroha", "katakana", "katakana-iroha", "disc", "circle", "square",
        "disclosure-open", "disclosure-closed", "cjk-earthly-branch", "cjk-heavenly-stem", "japanese-informal",
        "japanese-formal", "korean-hangul-formal", "korean-hanja-informal", "korean-hanja-formal",
        "simp-chinese-informal", "simp-chinese-formal", "trad-chinese-informal", "trad-chinese-formal",
        "cjk-ideographic", "ethiopic-numeric",
    };
    std::string l = lower(n);
    for (const char *k : kNames)
        if (l == k)
            return true;
    return false;
}

/* a descriptor's value as tokens (whitespace and comments dropped) */
struct Tokens {
    Tokenizer tz;
    std::vector<Token> t;
    size_t i = 0;
    explicit Tokens(std::string_view text) : tz(text)
    {
        for (Token k = tz.next(); k.type != TokenType::End; k = tz.next())
            if (k.type != TokenType::Whitespace)
                t.push_back(k);
    }
    bool end() const { return i >= t.size(); }
    const Token *peek() const { return end() ? nullptr : &t[i]; }
};

/* a <symbol>: a string or an identifier (images aren't drawn as markers here) */
bool symbol(Tokens &k, std::string &out)
{
    const Token *t = k.peek();
    if (!t || (t->type != TokenType::String && t->type != TokenType::Ident))
        return false;
    out = std::string(t->value);
    k.i++;
    return true;
}

bool integer(Tokens &k, long long &out)
{
    const Token *t = k.peek();
    if (!t || t->type != TokenType::Number || t->numeric_type != NumericType::Integer)
        return false;
    out = static_cast<long long>(t->number);
    k.i++;
    return true;
}

/* one descriptor into s (an invalid value leaves s as it was) */
void descriptor(CounterStyle &s, std::string_view name, std::string_view text)
{
    Tokens k(text);
    std::string n = lower(name);
    if (n == "system") {
        const Token *t = k.peek();
        if (!t || t->type != TokenType::Ident)
            return;
        std::string v = lower(t->value);
        k.i++;
        CounterStyle::System sys;
        if (v == "cyclic") sys = CounterStyle::System::Cyclic;
        else if (v == "numeric") sys = CounterStyle::System::Numeric;
        else if (v == "alphabetic") sys = CounterStyle::System::Alphabetic;
        else if (v == "symbolic") sys = CounterStyle::System::Symbolic;
        else if (v == "additive") sys = CounterStyle::System::Additive;
        else if (v == "fixed") {
            sys = CounterStyle::System::Fixed;
            long long first = 1;
            if (!k.end() && !integer(k, first))
                return;
            s.first = int(first);
        } else if (v == "extends") {
            const Token *e = k.peek();
            if (!e || e->type != TokenType::Ident)
                return;
            s.extends = predefined_name(e->value) ? lower(e->value) : std::string(e->value);
            k.i++;
            sys = CounterStyle::System::Extends;
        } else
            return;
        if (!k.end())
            return;
        s.system = sys;
        s.given |= kSystem;
    } else if (n == "symbols") {
        std::vector<std::string> list;
        std::string sym;
        while (symbol(k, sym))
            list.push_back(sym);
        if (!k.end() || list.empty())
            return;
        s.symbols = std::move(list);
        s.given |= kSymbols;
    } else if (n == "additive-symbols") {
        std::vector<std::pair<long long, std::string>> list;
        while (!k.end()) {
            long long w;
            std::string sym;
            if (integer(k, w)) {
                if (!symbol(k, sym))
                    return;
            } else if (!symbol(k, sym) || !integer(k, w)) {
                return;
            }
            if (w < 0 || (!list.empty() && w >= list.back().first))
                return; /* weights descending, non-negative */
            list.push_back({ w, sym });
            if (!k.end()) {
                if (k.peek()->type != TokenType::Comma)
                    return;
                k.i++;
            }
        }
        if (list.empty())
            return;
        s.additive = std::move(list);
        s.given |= kAdditive;
    } else if (n == "negative") {
        std::string a, b;
        if (!symbol(k, a))
            return;
        symbol(k, b);
        if (!k.end())
            return;
        s.negative_prefix = a;
        s.negative_suffix = b;
        s.given |= kNegative;
    } else if (n == "prefix" || n == "suffix") {
        std::string v;
        if (!symbol(k, v) || !k.end())
            return;
        (n == "prefix" ? s.prefix : s.suffix) = v;
        s.given |= n == "prefix" ? kPrefix : kSuffix;
    } else if (n == "range") {
        const Token *t = k.peek();
        if (t && t->type == TokenType::Ident && t->is_ident("auto")) {
            k.i++;
            if (k.end()) {
                s.range.clear();
                s.given |= kRange;
            }
            return;
        }
        std::vector<std::pair<long long, long long>> list;
        while (!k.end()) {
            long long lo, hi;
            auto bound = [&](long long &out, bool low) {
                const Token *b = k.peek();
                if (b && b->type == TokenType::Ident && b->is_ident("infinite")) {
                    out = low ? std::numeric_limits<long long>::min() : std::numeric_limits<long long>::max();
                    k.i++;
                    return true;
                }
                return integer(k, out);
            };
            if (!bound(lo, true) || !bound(hi, false) || lo > hi)
                return;
            list.push_back({ lo, hi });
            if (!k.end()) {
                if (k.peek()->type != TokenType::Comma)
                    return;
                k.i++;
            }
        }
        if (list.empty())
            return;
        s.range = std::move(list);
        s.given |= kRange;
    } else if (n == "pad") {
        long long len = -1;
        std::string sym;
        if (integer(k, len)) {
            if (!symbol(k, sym))
                return;
        } else if (!symbol(k, sym) || !integer(k, len)) {
            return;
        }
        if (len < 0 || !k.end())
            return;
        s.pad = int(std::min(len, 1000LL));
        s.pad_symbol = sym;
        s.given |= kPad;
    } else if (n == "fallback") {
        const Token *t = k.peek();
        if (!t || t->type != TokenType::Ident || k.t.size() != 1)
            return;
        s.fallback = predefined_name(t->value) ? lower(t->value) : std::string(t->value);
        s.given |= kFallback;
    }
}

/* whether a rule's descriptors make a style (css-counter-styles-3 3.1-3.2) */
bool valid(const CounterStyle &s)
{
    using S = CounterStyle::System;
    switch (s.system) {
    case S::Cyclic:
    case S::Fixed:
    case S::Symbolic: return !s.symbols.empty();
    case S::Alphabetic:
    case S::Numeric: return s.symbols.size() >= 2;
    case S::Additive: return !s.additive.empty();
    case S::Extends: return !(s.given & (kSymbols | kAdditive));
    }
    return false;
}

/* the auto range (css-counter-styles-3 3.1.6) */
bool in_range(const CounterStyle &s, long long v)
{
    using S = CounterStyle::System;
    if (s.range.empty()) {
        switch (s.system) {
        case S::Alphabetic:
        case S::Symbolic: return v >= 1;
        case S::Additive: return v >= 0;
        default: return true;
        }
    }
    for (auto [lo, hi] : s.range)
        if (v >= lo && v <= hi)
            return true;
    return false;
}

bool uses_negative(const CounterStyle &s)
{
    using S = CounterStyle::System;
    return s.system == S::Symbolic || s.system == S::Alphabetic || s.system == S::Numeric || s.system == S::Additive;
}

/* the code points of s (UTF-8), for pad's length */
size_t length(const std::string &s)
{
    size_t n = 0;
    for (unsigned char c : s)
        n += (c & 0xC0) != 0x80;
    return n;
}

/* 6.1: the system's algorithm, for a non-negative value in range; false when it can't */
bool algorithm(const CounterStyle &s, long long v, std::string &out)
{
    using S = CounterStyle::System;
    const std::vector<std::string> &sym = s.symbols;
    long long n = static_cast<long long>(sym.size());
    switch (s.system) {
    case S::Cyclic:
        out = sym[size_t(((v - 1) % n + n) % n)];
        return true;
    case S::Fixed:
        if (v < s.first || v - s.first >= n)
            return false;
        out = sym[size_t(v - s.first)];
        return true;
    case S::Symbolic: {
        if (v < 1)
            return false;
        const std::string &one = sym[size_t((v - 1) % n)];
        long long reps = (v + n - 1) / n;
        if (reps > 60)
            return false; /* absurdly long: the fallback (UAs may limit) */
        out.clear();
        for (long long i = 0; i < reps; i++)
            out += one;
        return true;
    }
    case S::Alphabetic:
        if (v < 1)
            return false;
        out.clear();
        while (v != 0) {
            v--;
            out = sym[size_t(v % n)] + out;
            v /= n;
        }
        return true;
    case S::Numeric:
        if (v == 0) {
            out = sym[0];
            return true;
        }
        out.clear();
        while (v != 0) {
            out = sym[size_t(v % n)] + out;
            v /= n;
        }
        return true;
    case S::Additive: {
        if (v == 0) {
            for (const auto &[w, symbol] : s.additive)
                if (w == 0) {
                    out = symbol;
                    return true;
                }
            return false;
        }
        out.clear();
        for (const auto &[w, symbol] : s.additive) {
            if (w == 0)
                continue;
            long long reps = v / w;
            if (reps > 100)
                return false;
            for (long long i = 0; i < reps; i++)
                out += symbol;
            v -= reps * w;
            if (v == 0)
                return true;
        }
        return false;
    }
    case S::Extends: return false;
    }
    return false;
}

} // namespace

CounterStyles::CounterStyles()
{
    std::unique_ptr<StyleSheet> sheet = parse_stylesheet(std::string(ua_counter_styles_css), ParseOptions {});
    for (const std::unique_ptr<Rule> &r : sheet->rules)
        if (r->type == RuleType::CounterStyle)
            add_rule(*sheet, *r);
}

void CounterStyles::add_rule(const StyleSheet &sheet, const Rule &rule)
{
    std::string name(rule.name);
    if (name.empty())
        return;
    std::string l = lower(name);
    /* these can't be redefined (css-counter-styles-3 3) */
    if (l == "none" || l == "decimal" || l == "disc" || l == "square" || l == "circle" || l == "disclosure-open" ||
        l == "disclosure-closed")
        if (styles_.count(l))
            return;
    if (predefined_name(name))
        name = l;
    CounterStyle s;
    for (const Declaration &d : rule.declarations)
        descriptor(s, d.name, sheet.text(d.value));
    if (valid(s))
        styles_[name] = std::move(s);
}

void CounterStyles::collect(const RuleSet &rules)
{
    std::vector<const AtRuleData *> order;
    for (const AtRuleData &r : rules.counter_style_rules())
        order.push_back(&r);
    std::stable_sort(order.begin(), order.end(), [](const AtRuleData *a, const AtRuleData *b) {
        if (a->origin != b->origin)
            return a->origin < b->origin;
        if (a->layer_order != b->layer_order)
            return a->layer_order < b->layer_order;
        return a->position < b->position;
    });
    for (const AtRuleData *r : order)
        add_rule(*r->sheet, *r->rule);
}

const CounterStyle *CounterStyles::find(std::string_view name) const
{
    auto it = styles_.find(name);
    if (it == styles_.end() && predefined_name(name))
        it = styles_.find(lower(name));
    return it == styles_.end() ? nullptr : &it->second;
}

bool CounterStyles::has(std::string_view name) const { return find(name) != nullptr; }

CounterStyle CounterStyles::resolved(std::string_view name) const
{
    const CounterStyle *s = find(name);
    if (!s)
        return *find("decimal");
    CounterStyle out = *s;
    /* follow extends (a cycle, or a missing base, is decimal: 6.1.7) */
    std::vector<std::string> seen { std::string(name) };
    while (out.system == CounterStyle::System::Extends) {
        std::string base = out.extends;
        if (std::find(seen.begin(), seen.end(), base) != seen.end() || !find(base))
            base = "decimal";
        seen.push_back(base);
        CounterStyle b = *find(base);
        b.given = 0;
        if (out.given & kNegative) b.negative_prefix = out.negative_prefix, b.negative_suffix = out.negative_suffix;
        if (out.given & kPrefix) b.prefix = out.prefix;
        if (out.given & kSuffix) b.suffix = out.suffix;
        if (out.given & kRange) b.range = out.range;
        if (out.given & kPad) b.pad = out.pad, b.pad_symbol = out.pad_symbol;
        if (out.given & kFallback) b.fallback = out.fallback;
        b.given = out.given | (b.system == CounterStyle::System::Extends ? 0 : kSystem);
        out = std::move(b);
        if (base == "decimal")
            break;
    }
    return out;
}

std::string CounterStyles::generate(const CounterStyle &s, std::string_view name, long long value, int depth) const
{
    auto fallback = [&]() {
        if (depth > 8 || s.fallback == name)
            return generate(resolved("decimal"), "decimal", value, 99);
        return generate(resolved(s.fallback), s.fallback, value, depth + 1);
    };
    if (!in_range(s, value))
        return depth > 8 ? std::to_string(value) : fallback();
    bool negative = value < 0 && uses_negative(s);
    long long v = negative ? -value : value;
    std::string out;
    if (!algorithm(s, v, out))
        return depth > 8 ? std::to_string(value) : fallback();
    /* pad counts the negative sign's symbols too (6.1.9) */
    size_t len = length(out) + (negative ? length(s.negative_prefix) + length(s.negative_suffix) : 0);
    std::string padding;
    for (size_t i = len; i < size_t(s.pad); i++)
        padding += s.pad_symbol;
    out = padding + out;
    if (negative)
        out = s.negative_prefix + out + s.negative_suffix;
    return out;
}

std::string CounterStyles::representation(std::string_view name, long long value) const
{
    if (lower(name) == "none")
        return {};
    std::string n = find(name) ? std::string(name) : "decimal";
    return generate(resolved(n), n, value, 0);
}

std::string CounterStyles::marker(std::string_view name, long long value) const
{
    if (lower(name) == "none")
        return {};
    std::string n = find(name) ? std::string(name) : "decimal";
    CounterStyle s = resolved(n);
    return s.prefix + generate(s, n, value, 0) + s.suffix;
}

std::string CounterStyles::representation(const Value &f, long long value, bool with_affixes) const
{
    /* symbols(): an anonymous style, system symbolic unless given, suffix " " (6.2) */
    CounterStyle s;
    s.suffix = " ";
    for (const Value &item : f.items) {
        if (item.kind == ValueKind::Keyword) {
            switch (item.id) {
            case ValueId::Cyclic: s.system = CounterStyle::System::Cyclic; break;
            case ValueId::Numeric: s.system = CounterStyle::System::Numeric; break;
            case ValueId::Alphabetic: s.system = CounterStyle::System::Alphabetic; break;
            case ValueId::Fixed: s.system = CounterStyle::System::Fixed; break;
            default: break;
            }
        } else if (item.kind == ValueKind::String) {
            s.symbols.push_back(item.text);
        }
    }
    if (!valid(s))
        return representation("decimal", value);
    std::string text = generate(s, "", value, 0);
    return with_affixes ? s.prefix + text + s.suffix : text;
}

} // namespace aperture::css

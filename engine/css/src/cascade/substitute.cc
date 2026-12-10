/* See substitute.h */
#include "substitute.h"
#include "registered.h"

#include "../values/strings.h"

#include <set>

namespace veyra::css {

namespace {

constexpr int kMaxDepth = 32;

std::string_view trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\n' || s.front() == '\r' || s.front() == '\f'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r' || s.back() == '\f'))
        s.remove_suffix(1);
    return s;
}

/* index of the ')' that closes the '(' before `from`, or npos */
size_t close_paren(std::string_view t, size_t from)
{
    int depth = 1;
    for (size_t i = from; i < t.size(); i++) {
        char c = t[i];
        if (c == '"' || c == '\'') {
            for (i++; i < t.size() && t[i] != c; i++)
                if (t[i] == '\\') i++;
        } else if (c == '\\') {
            i++;
        } else if (c == '/' && i + 1 < t.size() && t[i + 1] == '*') {
            size_t e = t.find("*/", i + 2);
            if (e == std::string_view::npos) return std::string_view::npos;
            i = e + 1;
        } else if (c == '(' || c == '[' || c == '{') {
            depth++;
        } else if (c == ')' || c == ']' || c == '}') {
            if (--depth == 0) return i;
        }
    }
    return std::string_view::npos;
}

bool is_var_at(std::string_view t, size_t i)
{
    if (i + 4 > t.size() || !equal_ignoring_ascii_case(t.substr(i, 4), "var("))
        return false;
    if (i > 0) {
        char p = t[i - 1];
        bool ident = (p >= 'a' && p <= 'z') || (p >= 'A' && p <= 'Z') || (p >= '0' && p <= '9') || p == '-' || p == '_' || (unsigned char)p >= 0x80;
        if (ident) return false; /* part of a longer function name */
    }
    return true;
}

} // namespace

bool contains_var(std::string_view t)
{
    for (size_t i = 0; i + 4 <= t.size(); i++)
        if (is_var_at(t, i))
            return true;
    return false;
}

bool substitute_vars(std::string_view text, const VarLookup &lookup, std::string &out, int depth)
{
    if (depth > kMaxDepth)
        return false;
    out.clear();
    size_t i = 0;
    while (i < text.size()) {
        char c = text[i];
        if (c == '"' || c == '\'') {
            size_t j = i + 1;
            for (; j < text.size() && text[j] != c; j++)
                if (text[j] == '\\') j++;
            out.append(text.substr(i, j + 1 - i));
            i = j + 1;
            continue;
        }
        if (!is_var_at(text, i)) {
            out.push_back(c);
            i++;
            continue;
        }
        size_t end = close_paren(text, i + 4);
        if (end == std::string_view::npos)
            return false;
        std::string_view args = text.substr(i + 4, end - (i + 4));
        /* name, then an optional fallback after the first top-level comma */
        size_t comma = std::string_view::npos;
        for (size_t k = 0, d = 0; k < args.size(); k++) {
            char a = args[k];
            if (a == '(' || a == '[' || a == '{') d++;
            else if (a == ')' || a == ']' || a == '}') d--;
            else if (a == ',' && d == 0) { comma = k; break; }
        }
        std::string_view name = trim(comma == std::string_view::npos ? args : args.substr(0, comma));
        if (name.size() < 3 || name[0] != '-' || name[1] != '-')
            return false;
        if (const std::string *v = lookup(name)) {
            out += *v;
        } else if (comma != std::string_view::npos) {
            std::string fb;
            if (!substitute_vars(args.substr(comma + 1), lookup, fb, depth + 1))
                return false;
            out.append(trim(fb));
        } else {
            return false;
        }
        i = end + 1;
    }
    return true;
}

std::map<std::string, std::string> resolve_custom_properties(const std::map<std::string, std::string> &cascaded,
                                                             const std::map<std::string, std::string> *parent)
{
    std::map<std::string, std::string> out;
    if (parent)
        out = *parent;
    std::map<std::string, std::string> done;   /* resolved own values */
    std::set<std::string> dropped, active;

    std::function<const std::string *(std::string_view)> resolve = [&](std::string_view name) -> const std::string * {
        std::string key(name);
        auto d = done.find(key);
        if (d != done.end()) return &d->second;
        if (dropped.count(key)) return nullptr;
        auto c = cascaded.find(key);
        if (c == cascaded.end()) {
            auto p = out.find(key); /* inherited, already resolved */
            return p == out.end() ? nullptr : &p->second;
        }
        if (active.count(key)) { /* a cycle: everything in it is invalid */
            return nullptr;
        }
        std::string_view raw = trim(c->second);
        if (equal_ignoring_ascii_case(raw, "initial")) { dropped.insert(key); return nullptr; }
        if (equal_ignoring_ascii_case(raw, "inherit") || equal_ignoring_ascii_case(raw, "unset")) {
            auto p = parent ? parent->find(key) : decltype(parent->find(key)){};
            if (parent && p != parent->end()) { done[key] = p->second; return &done[key]; }
            dropped.insert(key);
            return nullptr;
        }
        active.insert(key);
        std::string value;
        bool ok = substitute_vars(raw, resolve, value);
        active.erase(key);
        if (!ok || dropped.count(key)) { dropped.insert(key); return nullptr; }
        done[key] = std::string(trim(value));
        return &done[key];
    };
    for (const auto &kv : cascaded)
        resolve(kv.first);
    /* a cycle member found first may have resolved before the cycle closed: re-check */
    for (const auto &kv : cascaded) {
        if (dropped.count(kv.first)) out.erase(kv.first);
        else if (auto it = done.find(kv.first); it != done.end()) out[kv.first] = it->second;
    }
    return out;
}

} // namespace veyra::css

namespace veyra::css {

namespace {

bool ident_char(char p)
{
    return (p >= 'a' && p <= 'z') || (p >= 'A' && p <= 'Z') || (p >= '0' && p <= '9') || p == '-' || p == '_' || (unsigned char)p >= 0x80;
}

/* the length of a dashed function name at i ("--foo" of "--foo("), or 0 */
size_t call_at(std::string_view t, size_t i)
{
    if (i + 3 > t.size() || t[i] != '-' || t[i + 1] != '-') return 0;
    if (i > 0 && ident_char(t[i - 1])) return 0;
    size_t j = i + 2;
    while (j < t.size() && ident_char(t[j])) j++;
    if (j == i + 2 || j >= t.size() || t[j] != '(') return 0;
    return j - i;
}

std::string_view trimmed(std::string_view t)
{
    size_t b = 0, e = t.size();
    while (b < e && (t[b] == ' ' || t[b] == '\t' || t[b] == '\n' || t[b] == '\r' || t[b] == '\f')) b++;
    while (e > b && (t[e - 1] == ' ' || t[e - 1] == '\t' || t[e - 1] == '\n' || t[e - 1] == '\r' || t[e - 1] == '\f')) e--;
    return t.substr(b, e - b);
}

} // namespace

bool contains_function_call(std::string_view t)
{
    for (size_t i = 0; i + 3 <= t.size(); i++)
        if (call_at(t, i)) return true;
    return false;
}

bool substitute_functions(std::string_view text, const std::unordered_map<std::string, CustomFunction> &functions,
                          const VarLookup &lookup, std::string &out, int depth)
{
    if (depth > kMaxDepth)
        return false;
    out.clear();
    size_t i = 0;
    while (i < text.size()) {
        char c = text[i];
        if (c == '"' || c == '\'') {
            size_t j = i + 1;
            for (; j < text.size() && text[j] != c; j++)
                if (text[j] == '\\') j++;
            out.append(text.substr(i, j + 1 - i));
            i = j + 1;
            continue;
        }
        size_t n = call_at(text, i);
        if (!n) {
            out.push_back(c);
            i++;
            continue;
        }
        auto fit = functions.find(std::string(text.substr(i, n)));
        if (fit == functions.end()) return false;
        const CustomFunction &f = fit->second;
        size_t end = close_paren(text, i + n + 1);
        if (end == std::string_view::npos) return false;
        std::string_view args = text.substr(i + n + 1, end - (i + n + 1));

        /* the arguments, in the caller's context; {} wraps one that holds commas */
        std::vector<std::string> given;
        if (!trimmed(args).empty()) {
            size_t from = 0;
            for (size_t k = 0, d = 0; k <= args.size(); k++) {
                char a = k < args.size() ? args[k] : ',';
                if (k < args.size() && (a == '"' || a == '\'')) {
                    for (k++; k < args.size() && args[k] != a; k++)
                        if (args[k] == '\\') k++;
                    continue;
                }
                if (a == '(' || a == '[' || a == '{') d++;
                else if (a == ')' || a == ']' || a == '}') d--;
                else if (a == ',' && d == 0) {
                    std::string_view one = trimmed(args.substr(from, k - from));
                    if (one.size() >= 2 && one.front() == '{' && one.back() == '}') one = trimmed(one.substr(1, one.size() - 2));
                    std::string v;
                    if (!substitute_functions(one, functions, lookup, v, depth + 1)) return false;
                    given.push_back(std::move(v));
                    from = k + 1;
                }
            }
        }
        if (given.size() > f.params.size()) return false;

        /* parameters, then locals, visible over the caller's custom properties */
        std::map<std::string, std::string> scope;
        VarLookup inner = [&](std::string_view name) -> const std::string * {
            auto it = scope.find(std::string(name));
            if (it != scope.end()) return &it->second;
            return lookup(name);
        };
        auto evaluate = [&](std::string_view src, std::string &v) {
            std::string t;
            return substitute_vars(src, inner, t, depth + 1) && substitute_functions(t, functions, inner, v, depth + 1);
        };
        for (size_t k = 0; k < f.params.size(); k++) {
            const CustomFunction::Param &p = f.params[k];
            std::string v;
            if (k < given.size() && !given[k].empty()) v = given[k];
            else if (p.has_def) { if (!evaluate(p.def, v)) return false; }
            else return false;
            if (!p.type.empty() && !syntax_matches(p.type, v)) return false;
            scope[p.name] = std::move(v);
        }
        for (const auto &l : f.locals) {
            std::string v;
            if (evaluate(l.second, v)) scope[l.first] = std::move(v);
            else scope.erase(l.first); /* guaranteed-invalid */
        }
        if (!f.has_result) return false;
        std::string r;
        if (!evaluate(f.result, r)) return false;
        if (!f.returns.empty() && !syntax_matches(f.returns, r)) return false;
        out.append(trimmed(r));
        i = end + 1;
    }
    return true;
}

} // namespace veyra::css

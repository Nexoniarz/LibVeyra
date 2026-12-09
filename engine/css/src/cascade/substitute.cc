/* See substitute.h */
#include "substitute.h"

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

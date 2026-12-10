/* See registered.h */
#include "registered.h"

#include <functional>

#include "../parser/tokenizer.h"
#include "../values/longhands.h"
#include "../values/strings.h"
#include "../values/value.h"

#include <vector>

namespace veyra::css {

namespace {

std::string_view trim_ws(std::string_view s)
{
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; };
    while (!s.empty() && ws(s.front())) s.remove_prefix(1);
    while (!s.empty() && ws(s.back())) s.remove_suffix(1);
    return s;
}

bool css_wide(std::string_view s)
{
    for (const char *k : { "initial", "inherit", "unset", "revert", "revert-layer", "default" })
        if (equal_ignoring_ascii_case(s, k)) return true;
    return false;
}

/* one alternative of a syntax: a type name or an ident, and its multiplier ('+', '#' or 0) */
struct Term {
    std::string_view type; /* "length" for <length>; empty for an ident */
    std::string_view ident;
    char mult = 0;
};

bool known_type(std::string_view t)
{
    for (const char *k : { "length", "number", "percentage", "length-percentage", "color", "image", "url", "integer",
                           "angle", "time", "resolution", "transform-function", "custom-ident", "transform-list", "string" })
        if (t == k) return true;
    return false;
}

bool parse_syntax(std::string_view syntax, std::vector<Term> &out, bool &universal)
{
    universal = false;
    syntax = trim_ws(syntax);
    if (syntax == "*") { universal = true; return true; }
    if (syntax.empty()) return false;
    size_t i = 0;
    while (i <= syntax.size()) {
        size_t bar = syntax.find('|', i);
        std::string_view part = trim_ws(syntax.substr(i, bar == std::string_view::npos ? std::string_view::npos : bar - i));
        if (part.empty()) return false;
        Term t;
        if (part.back() == '+' || part.back() == '#') {
            t.mult = part.back();
            part.remove_suffix(1);
        }
        if (part.size() > 2 && part.front() == '<' && part.back() == '>') {
            t.type = part.substr(1, part.size() - 2);
            if (!known_type(t.type)) return false;
            if (t.type == "transform-list" && t.mult) return false; /* already a list */
        } else {
            for (char c : part)
                if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) return false;
            if (css_wide(part)) return false;
            t.ident = part;
        }
        out.push_back(t);
        if (bar == std::string_view::npos) break;
        i = bar + 1;
    }
    return !out.empty();
}

bool is_math_function(std::string_view n)
{
    for (const char *k : { "calc", "min", "max", "clamp", "round", "mod", "rem", "abs", "sign", "sin", "cos", "tan",
                           "asin", "acos", "atan", "atan2", "pow", "sqrt", "hypot", "log", "exp" })
        if (equal_ignoring_ascii_case(n, k)) return true;
    return false;
}

/* one component: [b, e) is a single token or a function with its arguments */
bool component_matches(const Term &t, const std::vector<Token> &tk, size_t b, size_t e)
{
    const Token &f = tk[b];
    bool single = e == b + 1;
    if (!t.type.size()) return single && f.type == TokenType::Ident && f.value == t.ident;
    std::string_view ty = t.type;
    auto delegate = [&](PropertyId id) { return check_declaration(nullptr, id, tk.data() + b, e - b); };
    auto dim = [&](Category c) {
        return single && f.type == TokenType::Dimension && unit_category(unit_by_name(f.value)) == c;
    };
    bool math = f.type == TokenType::Function && is_math_function(f.value);
    if (ty == "length") return dim(Category::Length) || (single && f.type == TokenType::Number && f.number == 0) || math;
    if (ty == "percentage") return (single && f.type == TokenType::Percentage) || math;
    if (ty == "length-percentage")
        return dim(Category::Length) || (single && (f.type == TokenType::Percentage || (f.type == TokenType::Number && f.number == 0))) || math;
    if (ty == "number") return (single && f.type == TokenType::Number) || math;
    if (ty == "integer") return (single && f.type == TokenType::Number && f.numeric_type == NumericType::Integer) || math;
    if (ty == "angle") return dim(Category::Angle) || math;
    if (ty == "time") return dim(Category::Time) || math;
    if (ty == "resolution") return dim(Category::Resolution) || math;
    if (ty == "string") return single && f.type == TokenType::String;
    if (ty == "url") return (single && f.type == TokenType::Url) || (f.type == TokenType::Function && equal_ignoring_ascii_case(f.value, "url"));
    if (ty == "custom-ident") return single && f.type == TokenType::Ident && !css_wide(f.value);
    if (ty == "color") return delegate(PropertyId::Color);
    if (ty == "image") return !(single && f.type == TokenType::Ident) && delegate(PropertyId::BackgroundImage);
    if (ty == "transform-function") return f.type == TokenType::Function && delegate(PropertyId::Transform);
    return false;
}

/* splits [b, e) into top-level components separated by whitespace (or by commas, for '#') */
bool split(const std::vector<Token> &tk, size_t b, size_t e, bool commas, std::vector<std::pair<size_t, size_t>> &out)
{
    int depth = 0;
    size_t start = b;
    auto close = [&](size_t end) {
        size_t s = start;
        while (s < end && tk[s].type == TokenType::Whitespace) s++;
        while (end > s && tk[end - 1].type == TokenType::Whitespace) end--;
        if (s == end) return !commas; /* runs of whitespace; an empty comma item is an error */
        out.emplace_back(s, end);
        return true;
    };
    for (size_t i = b; i < e; i++) {
        TokenType ty = tk[i].type;
        if (ty == TokenType::Function || ty == TokenType::LeftParen || ty == TokenType::LeftBracket || ty == TokenType::LeftBrace) depth++;
        else if (ty == TokenType::RightParen || ty == TokenType::RightBracket || ty == TokenType::RightBrace) depth--;
        else if (depth == 0 && (commas ? ty == TokenType::Comma : ty == TokenType::Whitespace)) {
            if (!close(i)) return false;
            start = i + 1;
        }
    }
    if (!close(e)) return false;
    return !out.empty();
}

} // namespace

bool syntax_valid(std::string_view syntax)
{
    std::vector<Term> t;
    bool u;
    return parse_syntax(syntax, t, u);
}

std::string_view syntax_single_type(std::string_view syntax)
{
    std::vector<Term> t;
    bool u;
    if (!parse_syntax(syntax, t, u) || u || t.size() != 1 || t[0].mult) return {};
    return t[0].type;
}

bool syntax_matches(std::string_view syntax, std::string_view value)
{
    std::vector<Term> terms;
    bool universal;
    if (!parse_syntax(syntax, terms, universal)) return false;
    if (universal) return true;
    std::string text(trim_ws(value));
    if (text.empty()) return false;
    Tokenizer tz(text);
    std::vector<Token> tk = tz.all();
    for (const Term &t : terms) {
        if (t.type == "transform-list") {
            if (!(tk.size() == 1 && tk[0].type == TokenType::Ident) && check_declaration(nullptr, PropertyId::Transform, tk.data(), tk.size()))
                return true;
            continue;
        }
        std::vector<std::pair<size_t, size_t>> parts;
        if (!split(tk, 0, tk.size(), t.mult == '#', parts)) continue;
        if (!t.mult && parts.size() != 1) continue;
        bool all = true;
        for (auto &p : parts) {
            if (t.mult == '#') { /* a comma-separated item is itself one component */
                std::vector<std::pair<size_t, size_t>> one;
                if (!split(tk, p.first, p.second, false, one) || one.size() != 1) { all = false; break; }
            }
            if (!component_matches(t, tk, p.first, p.second)) { all = false; break; }
        }
        if (all) return true;
    }
    return false;
}

namespace {

void collect_rules(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, PropertyRegistry &out)
{
    for (const auto &rp : rules) {
        const Rule &r = *rp;
        if (r.type == RuleType::Media || r.type == RuleType::Supports || r.type == RuleType::LayerBlock) {
            collect_rules(sheet, r.children, out);
            continue;
        }
        if (r.type != RuleType::Property) continue;
        RegisteredProperty p;
        bool has_syntax = false, has_inherits = false;
        for (const Declaration &d : r.declarations) {
            std::string v(trim_ws(sheet.text(d.value)));
            if (equal_ignoring_ascii_case(d.name, "syntax")) {
                if (v.size() < 2 || (v.front() != '"' && v.front() != '\'') || v.back() != v.front()) { has_syntax = false; break; }
                p.syntax = v.substr(1, v.size() - 2);
                has_syntax = true;
            } else if (equal_ignoring_ascii_case(d.name, "inherits")) {
                if (equal_ignoring_ascii_case(v, "true")) p.inherits = true;
                else if (equal_ignoring_ascii_case(v, "false")) p.inherits = false;
                else { has_inherits = false; break; }
                has_inherits = true;
            } else if (equal_ignoring_ascii_case(d.name, "initial-value")) {
                p.initial = v;
                p.has_initial = true;
            }
        }
        /* syntax and inherits are required; a non-universal syntax needs a matching initial value */
        if (!has_syntax || !has_inherits || !syntax_valid(p.syntax)) continue;
        if (trim_ws(p.syntax) != "*") {
            if (!p.has_initial || !syntax_matches(p.syntax, p.initial)) continue;
            std::string_view one = syntax_single_type(p.syntax);
            /* computationally independent: no font- or viewport-relative units in the initial value */
            if (one == "length" || one == "length-percentage") {
                Tokenizer tz(p.initial);
                bool dependent = false;
                for (const Token &t : tz.all())
                    if (t.type == TokenType::Dimension && unit_by_name(t.value) != Unit::Px &&
                        unit_category(unit_by_name(t.value)) == Category::Length) {
                        Unit u = unit_by_name(t.value);
                        dependent = !(u == Unit::Cm || u == Unit::Mm || u == Unit::Q || u == Unit::In || u == Unit::Pt || u == Unit::Pc);
                        if (dependent) break;
                    }
                if (dependent) continue;
            }
        }
        out[std::string(r.name)] = std::move(p);
    }
}

} // namespace

void collect_registered(const StyleSheet &sheet, PropertyRegistry &out) { collect_rules(sheet, sheet.rules, out); }

namespace {

/* "<length>" or "type(<length> | auto)" as a syntax string; empty for none or `*` */
std::string param_type(std::string_view t)
{
    t = trim_ws(t);
    if (t.size() > 6 && equal_ignoring_ascii_case(t.substr(0, 5), "type(") && t.back() == ')')
        t = trim_ws(t.substr(5, t.size() - 6));
    if (t == "*") return {};
    return std::string(t);
}

/* top-level comma pieces of t */
std::vector<std::string_view> split_commas(std::string_view t)
{
    std::vector<std::string_view> out;
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < t.size(); i++) {
        char c = t[i];
        if (c == '"' || c == '\'') {
            for (i++; i < t.size() && t[i] != c; i++)
                if (t[i] == '\\') i++;
        } else if (c == '(' || c == '[' || c == '{') depth++;
        else if (c == ')' || c == ']' || c == '}') depth--;
        else if (c == ',' && depth == 0) { out.push_back(t.substr(from, i - from)); from = i + 1; }
    }
    out.push_back(t.substr(from));
    return out;
}

bool parse_function_prelude(std::string_view pre, CustomFunction &f)
{
    size_t open = pre.find('(');
    if (open == std::string_view::npos) return false;
    int depth = 0;
    size_t close = std::string_view::npos;
    for (size_t i = open; i < pre.size(); i++) {
        if (pre[i] == '(') depth++;
        else if (pre[i] == ')' && --depth == 0) { close = i; break; }
    }
    if (close == std::string_view::npos) return false;
    std::string_view params = trim_ws(pre.substr(open + 1, close - open - 1));
    if (!params.empty())
        for (std::string_view p : split_commas(params)) {
            p = trim_ws(p);
            CustomFunction::Param par;
            size_t colon = std::string_view::npos;
            for (size_t i = 0, d = 0; i < p.size(); i++) {
                if (p[i] == '(') d++;
                else if (p[i] == ')') d--;
                else if (p[i] == ':' && d == 0) { colon = i; break; }
            }
            std::string_view head = trim_ws(colon == std::string_view::npos ? p : p.substr(0, colon));
            size_t sp = 0;
            while (sp < head.size() && head[sp] != ' ' && head[sp] != '\t' && head[sp] != '\n' && head[sp] != '<') sp++;
            std::string_view name = head.substr(0, sp);
            if (name.size() < 3 || name[0] != '-' || name[1] != '-') return false;
            par.name = std::string(name);
            par.type = param_type(head.substr(sp));
            if (!par.type.empty() && !syntax_valid(par.type)) return false;
            if (colon != std::string_view::npos) {
                par.def = std::string(trim_ws(p.substr(colon + 1)));
                par.has_def = true;
            }
            f.params.push_back(std::move(par));
        }
    std::string_view rest = trim_ws(pre.substr(close + 1));
    if (!rest.empty()) {
        if (rest.size() < 8 || !equal_ignoring_ascii_case(rest.substr(0, 7), "returns")) return false;
        f.returns = param_type(rest.substr(7));
        if (!f.returns.empty() && !syntax_valid(f.returns)) return false;
    }
    return true;
}

void collect_function_rules(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, FunctionRegistry &out,
                            const RuleConditions &c)
{
    auto applies = [&](const Rule &r) { return r.type == RuleType::LayerBlock || !c.applies || c.applies(sheet, r); };
    for (const auto &rp : rules) {
        const Rule &r = *rp;
        if (r.type == RuleType::Media || r.type == RuleType::Supports || r.type == RuleType::LayerBlock) {
            if (applies(r)) collect_function_rules(sheet, r.children, out, c);
            continue;
        }
        if (r.type != RuleType::Function) continue;
        CustomFunction f;
        if (!parse_function_prelude(sheet.text(r.prelude), f)) continue;
        auto take = [&](const std::vector<Declaration> &decls) {
            for (const Declaration &d : decls) {
                std::string v(trim_ws(sheet.text(d.value)));
                if (d.name.size() > 2 && d.name[0] == '-' && d.name[1] == '-') {
                    f.locals.emplace_back(std::string(d.name), std::move(v));
                } else if (equal_ignoring_ascii_case(d.name, "result")) {
                    f.result = std::move(v);
                    f.has_result = true;
                }
            }
        };
        take(r.declarations);
        /* the body's declarations in order, with those of the @media / @supports rules that apply */
        std::function<void(const std::vector<std::unique_ptr<Rule>> &)> body = [&](const std::vector<std::unique_ptr<Rule>> &kids) {
            for (const auto &k : kids) {
                if (k->type == RuleType::NestedDeclarations) take(k->declarations);
                else if ((k->type == RuleType::Media || k->type == RuleType::Supports) && applies(*k)) {
                    take(k->declarations);
                    body(k->children);
                }
            }
        };
        body(r.children);
        out[std::string(r.name)] = std::move(f);
    }
}

} // namespace

void collect_functions(const StyleSheet &sheet, FunctionRegistry &out, const RuleConditions &conditions)
{
    collect_function_rules(sheet, sheet.rules, out, conditions);
}

bool registry_matters(const PropertyRegistry &registry)
{
    for (const auto &kv : registry)
        if (!kv.second.inherits || kv.second.has_initial || kv.second.syntax != "*") return true;
    return false;
}

bool apply_registrations(const PropertyRegistry &registry, const std::map<std::string, std::string> &cascaded,
                         const std::map<std::string, std::string> *parent, std::map<std::string, std::string> &values)
{
    bool changed = false;
    for (const auto &[name, reg] : registry) {
        auto parent_value = [&]() -> const std::string * {
            if (!parent) return nullptr;
            auto it = parent->find(name);
            return it == parent->end() ? nullptr : &it->second;
        };
        /* what the property is when not set (or set to something invalid): inherited or initial */
        auto fallback = [&](bool inherit) -> const std::string * {
            if (inherit) if (const std::string *p = parent_value()) return p;
            return reg.has_initial ? &reg.initial : nullptr;
        };
        const std::string *want;
        auto own = cascaded.find(name);
        if (own != cascaded.end()) {
            std::string_view raw = trim_ws(own->second);
            if (equal_ignoring_ascii_case(raw, "initial")) want = fallback(false);
            else if (equal_ignoring_ascii_case(raw, "inherit")) want = fallback(true);
            else if (equal_ignoring_ascii_case(raw, "unset") || equal_ignoring_ascii_case(raw, "revert") ||
                     equal_ignoring_ascii_case(raw, "revert-layer"))
                want = fallback(reg.inherits);
            else {
                auto v = values.find(name);
                if (v != values.end() && syntax_matches(reg.syntax, v->second)) continue; /* valid: keep it */
                want = fallback(reg.inherits); /* invalid at computed-value time */
            }
        } else {
            want = fallback(reg.inherits);
        }
        auto cur = values.find(name);
        if (!want) {
            if (cur != values.end()) { values.erase(cur); changed = true; }
        } else if (cur == values.end() || cur->second != *want) {
            values[name] = *want;
            changed = true;
        }
    }
    return changed;
}

} // namespace veyra::css

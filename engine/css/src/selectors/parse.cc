/* Selector parsing: see parse.h. The shape follows Blink's CSSSelectorParser
 * (third_party/blink/renderer/core/css/parser/css_selector_parser.cc at 281b1cd8e528),
 * Copyright 2008 Apple, Google, BSD-3-Clause: see engine/css/LICENSE.chromium. */
#include "parse.h"

#include "../values/strings.h"

#include <algorithm>

namespace veyra::css {

namespace {

bool iequals_ascii(std::string_view a, std::string_view lower_b) { return equal_ignoring_ascii_case(a, lower_b); }

using T = Component::Type;

struct Ctx {
    const SelectorParseOptions &opt;
    int depth = 0;
};

constexpr int kMaxDepth = 64;

std::string lower(std::string_view s)
{
    std::string out(s);
    for (char &c : out)
        c = ascii_lower(c);
    return out;
}

class SelectorParser {
public:
    SelectorParser(const SelectorParseOptions &o) : opt_(o) {}

    std::optional<SelectorList> list(Stream &s, bool forgiving, bool relative, bool allow_pe, bool nested_rule);

private:
    bool complex(Stream &s, ComplexSelector &out, bool relative, bool allow_pe, bool nested_rule);
    bool compound(Stream &s, Compound &out, bool first, bool allow_pe, bool &saw_pe);
    bool pseudo(Stream &s, Component &out, bool allow_pe);
    bool attribute(Stream &s, Component &out);
    bool nth(Stream &s, ANPlusB &out);
    bool combinator(Stream &s, Combinator &out, bool &had_ws);
    void specificity(ComplexSelector &c);
    std::shared_ptr<const SelectorList> sub(Stream &s, bool forgiving, bool relative, bool allow_pe);

    const SelectorParseOptions &opt_;
    int depth_ = 0;
    bool in_has_ = false;
};

/* ---- an+b ---- */

bool int_of(std::string_view s, size_t &i, long long &v)
{
    size_t start = i;
    v = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        v = v * 10 + (s[i] - '0');
        if (v > 1000000000)
            v = 1000000000;
        i++;
    }
    return i > start;
}

/* "n", "n-", "n-3", "-n", "-n-3" as a dimension unit or identifier: returns false if not that shape.
   a is set by the caller; this fills the b part when present in the text. */
enum class NForm { None, N, NMinus, NMinusDigits };

bool parse_n_tail(std::string_view s, NForm &form, long long &b)
{
    /* s starts with n or N */
    if (s.empty() || (s[0] != 'n' && s[0] != 'N'))
        return false;
    if (s.size() == 1) { form = NForm::N; return true; }
    if (s[1] != '-')
        return false;
    if (s.size() == 2) { form = NForm::NMinus; return true; }
    size_t i = 2;
    long long v;
    if (!int_of(s, i, v) || i != s.size())
        return false;
    form = NForm::NMinusDigits;
    b = -v;
    return true;
}

bool SelectorParser::nth(Stream &s, ANPlusB &out)
{
    s.consume_ws();
    const Token t = s.peek();
    long long a = 0, b = 0;
    NForm form = NForm::None;
    auto signed_int = [&](bool required_sign, long long &v) -> bool {
        s.consume_ws();
        const Token &n = s.peek();
        if (n.type != TokenType::Number || n.numeric_type != NumericType::Integer)
            return false;
        if (required_sign && n.sign == Sign::None)
            return false;
        v = static_cast<long long>(n.number);
        s.consume();
        return true;
    };
    auto unsigned_int = [&](long long &v) -> bool {
        s.consume_ws();
        const Token &n = s.peek();
        if (n.type != TokenType::Number || n.numeric_type != NumericType::Integer || n.sign != Sign::None)
            return false;
        v = static_cast<long long>(n.number);
        s.consume();
        return true;
    };

    if (t.type == TokenType::Ident) {
        if (iequals_ascii(t.value, "odd")) { s.consume(); out = { 2, 1 }; s.consume_ws(); return true; }
        if (iequals_ascii(t.value, "even")) { s.consume(); out = { 2, 0 }; s.consume_ws(); return true; }
        std::string_view v = t.value;
        long long sign = 1;
        if (!v.empty() && v[0] == '-') { sign = -1; v.remove_prefix(1); }
        if (!parse_n_tail(v, form, b))
            return false;
        a = sign;
        s.consume();
    } else if (t.type == TokenType::Delimiter && t.delim == '+') {
        s.consume();
        const Token &n = s.peek();
        if (n.type != TokenType::Ident || !parse_n_tail(n.value, form, b))
            return false;
        a = 1;
        s.consume();
    } else if (t.type == TokenType::Number) {
        if (t.numeric_type != NumericType::Integer)
            return false;
        out = { 0, static_cast<int>(t.number) };
        s.consume();
        s.consume_ws();
        return true;
    } else if (t.type == TokenType::Dimension) {
        if (t.numeric_type != NumericType::Integer)
            return false;
        if (!parse_n_tail(t.value, form, b))
            return false;
        a = static_cast<long long>(t.number);
        s.consume();
    } else {
        return false;
    }

    switch (form) {
    case NForm::N: {
        s.consume_ws();
        const Token &n = s.peek();
        if (n.type == TokenType::Number && n.sign != Sign::None) {
            if (!signed_int(true, b)) return false;
        } else if (n.type == TokenType::Delimiter && (n.delim == '+' || n.delim == '-')) {
            bool neg = n.delim == '-';
            s.consume();
            if (!unsigned_int(b)) return false;
            if (neg) b = -b;
        }
        break;
    }
    case NForm::NMinus:
        if (!unsigned_int(b)) return false;
        b = -b;
        break;
    case NForm::NMinusDigits:
    case NForm::None: break;
    }
    out = { static_cast<int>(a), static_cast<int>(b) };
    s.consume_ws();
    return true;
}

/* ---- pieces ---- */

bool SelectorParser::attribute(Stream &s, Component &out)
{
    Stream in = s.block();
    in.consume_ws();
    out.type = T::Attribute;
    /* [ns|name ... ] */
    auto name_token = [&]() -> bool {
        const Token &t = in.peek();
        if (t.type == TokenType::Ident) {
            out.name = lower(t.value);
            in.consume();
            return true;
        }
        return false;
    };
    if (in.peek().is_delim('*') || in.peek().is_delim('|')) {
        /* *|name or |name */
        if (in.peek().is_delim('*')) {
            in.consume();
            if (!in.peek().is_delim('|')) return false;
        }
        in.consume();
        if (!name_token()) return false;
    } else {
        if (!name_token()) return false;
        if (in.peek().is_delim('|') ) {
            /* ns|name, but not |= */
            in.consume();
            if (!name_token()) return false;
        }
    }
    in.consume_ws();
    if (in.at_end()) {
        out.match = AttrMatch::Has;
        return true;
    }
    const Token &op = in.peek();
    switch (op.type) {
    case TokenType::IncludeMatch: out.match = AttrMatch::ContainsWord; break;
    case TokenType::DashMatch: out.match = AttrMatch::StartsWithSegment; break;
    case TokenType::PrefixMatch: out.match = AttrMatch::StartsWithString; break;
    case TokenType::SuffixMatch: out.match = AttrMatch::EndsWithString; break;
    case TokenType::SubstringMatch: out.match = AttrMatch::ContainsString; break;
    case TokenType::Delimiter:
        if (op.delim != '=') return false;
        out.match = AttrMatch::Exact;
        break;
    default: return false;
    }
    in.consume_including_ws();
    const Token &v = in.peek();
    if (v.type != TokenType::Ident && v.type != TokenType::String)
        return false;
    out.value = std::string(v.value);
    in.consume_including_ws();
    if (!in.at_end()) {
        const Token &f = in.peek();
        if (f.type != TokenType::Ident) return false;
        if (iequals_ascii(f.value, "i")) out.case_insensitive = true;
        else if (iequals_ascii(f.value, "s")) out.case_sensitive = true;
        else return false;
        in.consume_including_ws();
        if (!in.at_end()) return false;
    }
    return true;
}

std::shared_ptr<const SelectorList> SelectorParser::sub(Stream &s, bool forgiving, bool relative, bool allow_pe)
{
    if (++depth_ > kMaxDepth) { depth_--; return nullptr; }
    Stream in = s.block();
    std::optional<SelectorList> l = list(in, forgiving, relative, allow_pe, false);
    depth_--;
    if (!l)
        return nullptr;
    return std::make_shared<const SelectorList>(std::move(*l));
}

bool SelectorParser::pseudo(Stream &s, Component &out, bool allow_pe)
{
    /* at the first colon */
    s.consume();
    bool element = false;
    if (s.peek().type == TokenType::Colon) {
        s.consume();
        element = true;
    }
    const Token t = s.peek();
    if (t.type != TokenType::Ident && t.type != TokenType::Function)
        return false;
    bool functional = t.type == TokenType::Function;
    PseudoType type = pseudo_type_by_name(t.value, functional);
    if (type == PseudoType::Unknown)
        return false;
    bool is_elem = pseudo_type_is_element(type) || type == PseudoType::Part || type == PseudoType::Slotted;
    /* legacy single-colon pseudo-elements */
    bool legacy_elem = !element && (type == PseudoType::Before || type == PseudoType::After ||
                                    type == PseudoType::FirstLine || type == PseudoType::FirstLetter);
    if (element && !is_elem)
        return false;
    if (!element && is_elem && !legacy_elem)
        return false;
    if (is_elem && !allow_pe)
        return false;
    out.pseudo = type;
    out.type = is_elem ? T::PseudoElement : T::PseudoClass;

    if (!functional) {
        s.consume();
        return true;
    }

    switch (type) {
    case PseudoType::Is: case PseudoType::Where: case PseudoType::Any:
        out.list = sub(s, true, false, false);
        return out.list != nullptr;
    case PseudoType::Not:
        out.list = sub(s, false, false, false);
        return out.list != nullptr;
    case PseudoType::Has:
        if (in_has_) return false; /* :has() does not nest */
        in_has_ = true;
        out.list = sub(s, false, true, false);
        in_has_ = false;
        return out.list != nullptr;
    case PseudoType::Host: case PseudoType::HostContext: case PseudoType::Slotted: {
        /* a compound selector */
        out.list = sub(s, false, false, false);
        if (!out.list || out.list->items.size() != 1 || out.list->items[0].compounds.size() != 1) return false;
        return true;
    }
    case PseudoType::Part: {
        Stream in = s.block();
        in.consume_ws();
        while (!in.at_end()) {
            const Token &a = in.peek();
            if (a.type != TokenType::Ident) return false;
            out.args.push_back(std::string(a.value));
            in.consume_including_ws();
        }
        return !out.args.empty();
    }
    case PseudoType::State: {
        Stream in = s.block();
        in.consume_ws();
        const Token &a = in.peek();
        if (a.type != TokenType::Ident) return false;
        out.name = std::string(a.value);
        in.consume_including_ws();
        return in.at_end();
    }
    case PseudoType::NthChild: case PseudoType::NthLastChild: {
        Stream in = s.block();
        if (!nth(in, out.nth)) return false;
        if (!in.at_end()) {
            const Token &of = in.peek();
            if (of.type != TokenType::Ident || !iequals_ascii(of.value, "of")) return false;
            in.consume_including_ws();
            if (++depth_ > kMaxDepth) return false;
            std::optional<SelectorList> l = list(in, false, false, false, false);
            depth_--;
            if (!l) return false;
            out.list = std::make_shared<const SelectorList>(std::move(*l));
        }
        return true;
    }
    case PseudoType::NthOfType: case PseudoType::NthLastOfType: {
        Stream in = s.block();
        return nth(in, out.nth) && in.at_end();
    }
    case PseudoType::Lang: {
        Stream in = s.block();
        in.consume_ws();
        for (;;) {
            const Token &a = in.peek();
            if (a.type != TokenType::Ident && a.type != TokenType::String) return false;
            out.args.push_back(lower(a.value));
            in.consume_including_ws();
            if (in.at_end()) break;
            if (!consume_comma(in)) return false;
        }
        return true;
    }
    case PseudoType::Dir: {
        Stream in = s.block();
        in.consume_ws();
        const Token &a = in.peek();
        if (a.type != TokenType::Ident) return false;
        out.name = lower(a.value);
        if (out.name != "ltr" && out.name != "rtl") return false;
        in.consume_including_ws();
        return in.at_end();
    }
    default: {
        /* ::part(a b), ::highlight(x), :state(x), ::view-transition-*(name) and the like: names kept,
           and the selector valid; the host decides what they mean */
        Stream in = s.block();
        in.consume_ws();
        while (!in.at_end()) {
            const Token &a = in.peek();
            if (a.type == TokenType::Ident) out.args.push_back(std::string(a.value));
            else if (a.is_delim('*')) out.args.push_back("*");
            else if (a.type != TokenType::Whitespace && a.type != TokenType::Comma) {
                /* anything else (an+b, selectors) is kept unparsed; skip the token or block */
            }
            if (a.block == BlockType::Start) in.block();
            else in.consume();
        }
        return true;
    }
    }
}

bool SelectorParser::compound(Stream &s, Compound &out, bool first, bool allow_pe, bool &saw_pe)
{
    (void)first;
    bool any = false;
    bool have_type = false;
    for (;;) {
        const Token &t = s.peek();
        Component c;
        if (!have_type && !any && (t.type == TokenType::Ident || t.is_delim('*') || t.is_delim('|'))) {
            /* type selector, maybe with a namespace prefix */
            std::string name;
            bool universal = false;
            auto one = [&]() -> bool {
                const Token &x = s.peek();
                if (x.type == TokenType::Ident) { name = lower(x.value); universal = false; s.consume(); return true; }
                if (x.is_delim('*')) { universal = true; s.consume(); return true; }
                return false;
            };
            if (s.peek().is_delim('|')) {
                s.consume();
                if (!one()) return false;
            } else {
                if (!one()) return false;
                if (s.peek().is_delim('|')) { /* ns|name; not |= (a different token) */
                    s.consume();
                    if (!one()) return false;
                }
            }
            if (universal) c.type = T::Universal;
            else { c.type = T::TagName; c.name = name; }
            have_type = true;
        } else if (t.type == TokenType::Hash) {
            if (t.hash != HashType::Id) return false;
            c.type = T::Id;
            c.name = std::string(t.value);
            s.consume();
        } else if (t.is_delim('.')) {
            s.consume();
            const Token &n = s.peek();
            if (n.type != TokenType::Ident) return false;
            c.type = T::Class;
            c.name = std::string(n.value);
            s.consume();
        } else if (t.type == TokenType::LeftBracket) {
            if (!attribute(s, c)) return false;
        } else if (t.type == TokenType::Colon) {
            if (!pseudo(s, c, allow_pe)) return false;
            if (c.type == T::PseudoElement) {
                /* ::part() and ::slotted() and ::before / ::after may be followed by another pseudo-element */
                bool chainable = false;
                for (const Component &p : out.parts)
                    if (p.type == T::PseudoElement) {
                        bool shadow = p.pseudo == PseudoType::Part || p.pseudo == PseudoType::Slotted;
                        bool now_shadow = c.pseudo == PseudoType::Part || c.pseudo == PseudoType::Slotted;
                        if ((shadow && !now_shadow) ||
                            ((p.pseudo == PseudoType::Before || p.pseudo == PseudoType::After) && c.pseudo == PseudoType::Marker))
                            chainable = true;
                    }
                if (saw_pe && !chainable) return false;
                saw_pe = true;
            }
        } else if (t.is_delim('&')) {
            c.type = T::Nesting;
            c.list = opt_.parent;
            s.consume();
        } else {
            break;
        }
        out.parts.push_back(std::move(c));
        any = true;
        /* a pseudo-element's own pseudo-classes may follow, but nothing but those */
    }
    if (!any)
        return false;
    /* after a pseudo-element only pseudo-classes (user-action ones) may follow */
    bool after_pe = false;
    PseudoType last_pe = PseudoType::Unknown;
    for (const Component &c : out.parts) {
        if (after_pe && c.type != T::PseudoClass && c.type != T::PseudoElement)
            return false;
        if (after_pe && c.type == T::PseudoClass) {
            /* ::slotted() takes no pseudo-classes; ::part() none that look at the tree; others only :state() is out */
            if (last_pe == PseudoType::Slotted) return false;
            if (last_pe == PseudoType::Part && c.pseudo == PseudoType::Has) return false;
            if (last_pe != PseudoType::Part && c.pseudo == PseudoType::State) return false;
        }
        if (c.type == T::PseudoElement) {
            if (after_pe && last_pe != PseudoType::Part && last_pe != PseudoType::Slotted && false) return false;
            after_pe = true;
            last_pe = c.pseudo;
        }
    }
    return true;
}

bool SelectorParser::combinator(Stream &s, Combinator &out, bool &had_ws)
{
    size_t at = s.save();
    had_ws = s.peek().type == TokenType::Whitespace;
    s.consume_ws();
    const Token &t = s.peek();
    if (t.type == TokenType::Delimiter) {
        Combinator c = Combinator::None;
        if (t.delim == '>') c = Combinator::Child;
        else if (t.delim == '+') c = Combinator::NextSibling;
        else if (t.delim == '~') c = Combinator::SubsequentSibling;
        if (c != Combinator::None) {
            s.consume_including_ws();
            out = c;
            return true;
        }
    }
    if (had_ws && !s.at_end() && t.type != TokenType::Comma) {
        out = Combinator::Descendant;
        return true;
    }
    s.restore(at);
    out = Combinator::None;
    return false;
}

void SelectorParser::specificity(ComplexSelector &c)
{
    uint32_t spec = 0;
    auto add = [&](uint32_t ids, uint32_t classes, uint32_t types) {
        spec = add_specificity(spec, (std::min(ids, 1023u) << 20) | (std::min(classes, 1023u) << 10) | std::min(types, 1023u));
    };
    for (const Compound &comp : c.compounds)
        for (const Component &p : comp.parts) {
            switch (p.type) {
            case T::Universal: break;
            case T::TagName: add(0, 0, 1); break;
            case T::Id: add(1, 0, 0); break;
            case T::Class: case T::Attribute: add(0, 1, 0); break;
            case T::PseudoElement: add(0, 0, 1); break;
            case T::Nesting:
                /* & is :is(parent): the parent's most specific selector; at the top level, :scope */
                if (p.list) spec = add_specificity(spec, p.list->max_specificity());
                else if (!opt_.scoped) add(0, 1, 0);
                break;
            case T::PseudoClass:
                switch (p.pseudo) {
                case PseudoType::Where: break;
                case PseudoType::Is: case PseudoType::Any: case PseudoType::Not: case PseudoType::Has:
                    if (p.list) spec = add_specificity(spec, p.list->max_specificity());
                    break;
                case PseudoType::NthChild: case PseudoType::NthLastChild:
                    add(0, 1, 0);
                    if (p.list) spec = add_specificity(spec, p.list->max_specificity());
                    break;
                default: add(0, 1, 0); break;
                }
                break;
            }
        }
    c.specificity = spec;
}

bool SelectorParser::complex(Stream &s, ComplexSelector &out, bool relative, bool allow_pe, bool nested_rule)
{
    s.consume_ws();
    if (relative || nested_rule) {
        /* a leading combinator: :has(> a), and in a nested rule > a means & > a */
        const Token &t = s.peek();
        if (t.type == TokenType::Delimiter && (t.delim == '>' || t.delim == '+' || t.delim == '~')) {
            out.leading = t.delim == '>' ? Combinator::Child : t.delim == '+' ? Combinator::NextSibling : Combinator::SubsequentSibling;
            s.consume_including_ws();
        } else if (relative) {
            out.leading = Combinator::Descendant;
        }
    }
    bool saw_pe = false;
    Combinator comb = Combinator::None;
    for (;;) {
        Compound c;
        c.combinator = comb;
        if (!compound(s, c, out.compounds.empty(), allow_pe, saw_pe))
            return false;
        for (const Component &p : c.parts) {
            if (p.type == T::Nesting) out.contains_nesting = true;
            if (opt_.scoped && p.type == T::PseudoClass && p.pseudo == PseudoType::Scope) out.contains_nesting = true;
            if (p.type == T::PseudoElement) out.pseudo_element = pseudo_element_of(p.pseudo);
        }
        out.compounds.push_back(std::move(c));
        bool ws = false;
        if (!combinator(s, comb, ws))
            break;
        if (saw_pe)
            return false; /* nothing after a pseudo-element but its pseudo-classes */
    }
    if (!s.at_end() && s.peek().type != TokenType::Comma)
        return false;
    if (nested_rule && !out.contains_nesting && !relative) {
        /* a relative selector in a nested rule: implied "& " in front */
        Compound amp;
        Component n;
        n.type = T::Nesting;
        n.list = opt_.parent;
        amp.parts.push_back(std::move(n));
        Combinator lead = out.leading == Combinator::None ? Combinator::Descendant : out.leading;
        out.compounds.front().combinator = lead;
        out.compounds.insert(out.compounds.begin(), std::move(amp));
        out.leading = Combinator::None;
        out.contains_nesting = true;
    }
    specificity(out);
    return true;
}

std::optional<SelectorList> SelectorParser::list(Stream &s, bool forgiving, bool relative, bool allow_pe, bool nested_rule)
{
    SelectorList l;
    s.consume_ws();
    for (;;) {
        size_t at = s.save();
        ComplexSelector c;
        /* take one complex selector's tokens: up to the next top-level comma */
        size_t from = s.save();
        (void)from;
        bool ok = complex(s, c, relative, allow_pe, nested_rule);
        if (ok) {
            l.items.push_back(std::move(c));
        } else if (forgiving) {
            /* skip to the next comma: that selector is dropped, the others stay */
            s.restore(at);
            while (!s.at_end() && s.peek().type != TokenType::Comma) {
                if (s.peek().block == BlockType::Start) s.block();
                else s.consume();
            }
        } else {
            return std::nullopt;
        }
        s.consume_ws();
        if (s.at_end())
            break;
        if (s.peek().type != TokenType::Comma)
            return forgiving ? std::optional<SelectorList>(std::move(l)) : std::nullopt;
        s.consume_including_ws();
        if (s.at_end()) {
            if (forgiving) break;
            return std::nullopt; /* trailing comma */
        }
    }
    if (l.items.empty() && !forgiving)
        return std::nullopt;
    return l;
}

} // namespace

std::optional<SelectorList> parse_selector_list(Stream s, const SelectorParseOptions &options)
{
    SelectorParser p(options);
    std::optional<SelectorList> l = p.list(s, false, false, options.allow_pseudo_element, options.nested);
    if (!l || l->items.empty())
        return std::nullopt;
    return l;
}

} // namespace veyra::css

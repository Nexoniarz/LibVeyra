/* Selector matching: see match.h. */
#include "match.h"

#include "../values/strings.h"

#include <algorithm>

namespace veyra::css {

namespace {

using T = Component::Type;

struct Matcher {
    const MatchContext &ctx;
    const MatchDom &dom;
    int depth = 0;

    bool tag_equals(ElementHandle e, const std::string &name) const
    {
        std::string_view ln = dom.local_name(e);
        if (ln.size() != name.size())
            return false;
        if (dom.is_html(e) || ctx.quirks)
            return equal_ignoring_ascii_case(ln, name);
        return ln == name;
    }

    bool value_ci_default(std::string_view attr) const
    {
        static const char *const kNames[] = { "accept", "accept-charset", "align", "alink", "axis", "bgcolor", "charset",
            "checked", "clear", "codetype", "color", "compact", "declare", "defer", "dir", "direction", "disabled",
            "enctype", "face", "frame", "hreflang", "http-equiv", "lang", "language", "link", "media", "method",
            "multiple", "nohref", "noresize", "noshade", "nowrap", "readonly", "rel", "rev", "rules", "scope",
            "scrolling", "selected", "shape", "target", "text", "type", "valign", "valuetype", "vlink" };
        for (const char *n : kNames)
            if (attr == n)
                return true;
        return false;
    }

    static bool eq(std::string_view a, std::string_view b, bool ci)
    {
        if (a.size() != b.size())
            return false;
        if (!ci)
            return a == b;
        for (size_t i = 0; i < a.size(); i++)
            if (ascii_lower(a[i]) != ascii_lower(b[i]))
                return false;
        return true;
    }
    static bool starts(std::string_view a, std::string_view p, bool ci) { return a.size() >= p.size() && eq(a.substr(0, p.size()), p, ci); }
    static bool ends(std::string_view a, std::string_view p, bool ci) { return a.size() >= p.size() && eq(a.substr(a.size() - p.size()), p, ci); }

    bool attribute(ElementHandle e, const Component &c) const
    {
        std::string_view v;
        if (!dom.attribute(e, c.name, v))
            return false;
        if (c.match == AttrMatch::Has)
            return true;
        bool ci = c.case_insensitive || (!c.case_sensitive && dom.is_html(e) && value_ci_default(c.name));
        const std::string &w = c.value;
        switch (c.match) {
        case AttrMatch::Has: return true;
        case AttrMatch::Exact: return eq(v, w, ci);
        case AttrMatch::ContainsWord: {
            if (w.empty() || w.find_first_of(" \t\n\r\f") != std::string::npos)
                return false;
            size_t i = 0;
            while (i < v.size()) {
                while (i < v.size() && (v[i] == ' ' || v[i] == '\t' || v[i] == '\n' || v[i] == '\r' || v[i] == '\f'))
                    i++;
                size_t j = i;
                while (j < v.size() && !(v[j] == ' ' || v[j] == '\t' || v[j] == '\n' || v[j] == '\r' || v[j] == '\f'))
                    j++;
                if (j > i && eq(v.substr(i, j - i), w, ci))
                    return true;
                i = j;
            }
            return false;
        }
        case AttrMatch::ContainsString: {
            if (w.empty()) return false;
            if (!ci) return v.find(w) != std::string_view::npos;
            for (size_t i = 0; i + w.size() <= v.size(); i++)
                if (eq(v.substr(i, w.size()), w, true)) return true;
            return false;
        }
        case AttrMatch::StartsWithSegment:
            return eq(v, w, ci) || (v.size() > w.size() && starts(v, w, ci) && v[w.size()] == '-');
        case AttrMatch::StartsWithString: return !w.empty() && starts(v, w, ci);
        case AttrMatch::EndsWithString: return !w.empty() && ends(v, w, ci);
        }
        return false;
    }

    ElementHandle root_of(ElementHandle e) const
    {
        while (ElementHandle p = dom.parent(e))
            e = p;
        return e;
    }

    bool is_scope(ElementHandle e) const
    {
        if (ctx.scope)
            return e == ctx.scope;
        return dom.parent(e) == nullptr;
    }

    bool lang(ElementHandle e, const std::vector<std::string> &ranges) const
    {
        std::string_view v;
        ElementHandle x = e;
        while (x && !dom.attribute(x, "lang", v))
            x = dom.parent(x);
        if (!x)
            return false;
        std::string tag(v);
        for (char &c : tag)
            c = ascii_lower(c);
        for (const std::string &r : ranges) {
            if (r == "*") { if (!tag.empty()) return true; continue; }
            if (r.empty()) { if (tag.empty()) return true; continue; }
            if (tag == r || (tag.size() > r.size() && tag.compare(0, r.size(), r) == 0 && tag[r.size()] == '-'))
                return true;
        }
        return false;
    }

    /* position among siblings, counting only those that satisfy `counts` */
    template <typename F> int index(ElementHandle e, bool from_end, F counts) const
    {
        int n = 1;
        for (ElementHandle s = from_end ? dom.next_sibling(e) : dom.previous_sibling(e); s;
             s = from_end ? dom.next_sibling(s) : dom.previous_sibling(s))
            if (counts(s))
                n++;
        return n;
    }

    /* plain :nth-child / :nth-last-child position, through the context's cache when it has one */
    int child_index(ElementHandle e, bool from_end) const
    {
        SiblingIndexCache *cache = ctx.sibling_index;
        if (!cache) return index(e, from_end, [](ElementHandle) { return true; });
        auto &map = from_end ? cache->from_end : cache->from_start;
        if (auto it = map.find(e); it != map.end()) return it->second;
        /* walk to the nearest sibling already known (or the end of the run), then fill in back to e */
        std::vector<ElementHandle> path { e };
        int base = 0;
        for (ElementHandle s = from_end ? dom.next_sibling(e) : dom.previous_sibling(e); s;
             s = from_end ? dom.next_sibling(s) : dom.previous_sibling(s)) {
            if (auto it = map.find(s); it != map.end()) { base = it->second; break; }
            path.push_back(s);
        }
        for (size_t k = path.size(); k-- > 0;) map[path[k]] = ++base;
        return base;
    }

    bool pseudo_class(ElementHandle e, const Component &c)
    {
        uint32_t st = dom.states(e);
        auto bit = [&](uint32_t b) { return (st & b) != 0; };
        switch (c.pseudo) {
        case PseudoType::Hover: return bit(kStateHover);
        case PseudoType::Active: return bit(kStateActive);
        case PseudoType::Focus: return bit(kStateFocus);
        case PseudoType::FocusVisible: return bit(kStateFocusVisible);
        case PseudoType::FocusWithin: return bit(kStateFocusWithin);
        case PseudoType::Visited: return bit(kStateVisited);
        case PseudoType::Link: case PseudoType::AnyLink: return bit(kStateLink);
        case PseudoType::Checked: return bit(kStateChecked);
        case PseudoType::Indeterminate: return bit(kStateIndeterminate);
        case PseudoType::Disabled: return bit(kStateDisabled);
        case PseudoType::Enabled: return bit(kStateEnabled);
        case PseudoType::Required: return bit(kStateRequired);
        case PseudoType::Optional: return bit(kStateOptional);
        case PseudoType::ReadOnly: return bit(kStateReadOnly);
        case PseudoType::ReadWrite: return bit(kStateReadWrite);
        case PseudoType::PlaceholderShown: return bit(kStatePlaceholderShown);
        case PseudoType::Target: return bit(kStateTarget);
        case PseudoType::Default: return bit(kStateDefault);
        case PseudoType::Valid: return bit(kStateValid);
        case PseudoType::Invalid: return bit(kStateInvalid);
        case PseudoType::InRange: return bit(kStateInRange);
        case PseudoType::OutOfRange: return bit(kStateOutOfRange);
        case PseudoType::Autofill: return bit(kStateAutofill);
        case PseudoType::Fullscreen: case PseudoType::FullScreen: return bit(kStateFullscreen);
        case PseudoType::Modal: return bit(kStateModal);
        case PseudoType::PopoverOpen: return bit(kStatePopoverOpen);
        case PseudoType::Open: return bit(kStateOpen);
        case PseudoType::UserValid: return bit(kStateUserValid);
        case PseudoType::UserInvalid: return bit(kStateUserInvalid);
        case PseudoType::Defined: return !bit(kStateUndefinedCustom);
        case PseudoType::Root: return dom.parent(e) == nullptr;
        case PseudoType::Scope: return is_scope(e);
        case PseudoType::Empty: return !dom.has_content(e);
        case PseudoType::FirstChild: return dom.previous_sibling(e) == nullptr;
        case PseudoType::LastChild: return dom.next_sibling(e) == nullptr;
        case PseudoType::OnlyChild: return dom.previous_sibling(e) == nullptr && dom.next_sibling(e) == nullptr;
        case PseudoType::FirstOfType: case PseudoType::LastOfType: case PseudoType::OnlyOfType: {
            std::string_view n = dom.local_name(e);
            bool prev = false, next = false;
            for (ElementHandle s = dom.previous_sibling(e); s && !prev; s = dom.previous_sibling(s))
                prev = dom.local_name(s) == n;
            for (ElementHandle s = dom.next_sibling(e); s && !next; s = dom.next_sibling(s))
                next = dom.local_name(s) == n;
            if (c.pseudo == PseudoType::FirstOfType) return !prev;
            if (c.pseudo == PseudoType::LastOfType) return !next;
            return !prev && !next;
        }
        case PseudoType::NthChild: case PseudoType::NthLastChild: {
            bool last = c.pseudo == PseudoType::NthLastChild;
            if (c.list && !match_list(*c.list, e))
                return false;
            int i = c.list ? index(e, last, [&](ElementHandle s) { return match_list(*c.list, s); }) : child_index(e, last);
            return c.nth.matches(i);
        }
        case PseudoType::NthOfType: case PseudoType::NthLastOfType: {
            std::string_view n = dom.local_name(e);
            int i = index(e, c.pseudo == PseudoType::NthLastOfType, [&](ElementHandle s) { return dom.local_name(s) == n; });
            return c.nth.matches(i);
        }
        case PseudoType::Is: case PseudoType::Where: case PseudoType::Any: return c.list && match_list(*c.list, e);
        case PseudoType::Not: return !(c.list && match_list(*c.list, e));
        case PseudoType::Has: return c.list && has(*c.list, e);
        case PseudoType::Lang: return lang(e, c.args);
        case PseudoType::Dir: return (c.name == "rtl") == dom.is_rtl(e);
        default: return false; /* parsed, but nothing here says when it applies */
        }
    }

    bool component(ElementHandle e, const Component &c)
    {
        switch (c.type) {
        case T::Universal: return true;
        case T::TagName: return tag_equals(e, c.name);
        case T::Id: return dom.id(e) == c.name;
        case T::Class: return dom.has_class(e, c.name);
        case T::Attribute: return attribute(e, c);
        case T::PseudoClass: return pseudo_class(e, c);
        case T::PseudoElement: return true; /* the originating element is what matches */
        case T::Nesting:
            if (c.list)
                return match_list(*c.list, e);
            return is_scope(e);
        }
        return false;
    }

    bool compound(ElementHandle e, const Compound &comp)
    {
        for (const Component &c : comp.parts)
            if (!component(e, c))
                return false;
        return true;
    }

    bool from(const ComplexSelector &s, size_t idx, ElementHandle e)
    {
        if (!compound(e, s.compounds[idx]))
            return false;
        if (idx == 0)
            return true;
        switch (s.compounds[idx].combinator) {
        case Combinator::Child: {
            ElementHandle p = dom.parent(e);
            return p && from(s, idx - 1, p);
        }
        case Combinator::Descendant:
            for (ElementHandle p = dom.parent(e); p; p = dom.parent(p))
                if (from(s, idx - 1, p))
                    return true;
            return false;
        case Combinator::NextSibling: {
            ElementHandle p = dom.previous_sibling(e);
            return p && from(s, idx - 1, p);
        }
        case Combinator::SubsequentSibling:
            for (ElementHandle p = dom.previous_sibling(e); p; p = dom.previous_sibling(p))
                if (from(s, idx - 1, p))
                    return true;
            return false;
        case Combinator::None: return false;
        }
        return false;
    }

    bool match_complex(const ComplexSelector &s, ElementHandle e) { return !s.compounds.empty() && from(s, s.compounds.size() - 1, e); }

    bool match_list(const SelectorList &l, ElementHandle e)
    {
        if (++depth > 200) { depth--; return false; }
        bool r = false;
        for (const ComplexSelector &s : l.items)
            if (match_complex(s, e)) { r = true; break; }
        depth--;
        return r;
    }

    /* relative selector against its anchor: the leftmost compound must stand in the leading
       combinator's relation to the anchor */
    bool relative_from(const ComplexSelector &s, size_t idx, ElementHandle e, ElementHandle anchor)
    {
        if (!compound(e, s.compounds[idx]))
            return false;
        if (idx == 0) {
            switch (s.leading) {
            case Combinator::Child: return dom.parent(e) == anchor;
            case Combinator::NextSibling: return dom.previous_sibling(e) == anchor;
            case Combinator::SubsequentSibling:
                for (ElementHandle p = dom.previous_sibling(e); p; p = dom.previous_sibling(p))
                    if (p == anchor) return true;
                return false;
            default:
                for (ElementHandle p = dom.parent(e); p; p = dom.parent(p))
                    if (p == anchor) return true;
                return false;
            }
        }
        switch (s.compounds[idx].combinator) {
        case Combinator::Child: {
            ElementHandle p = dom.parent(e);
            return p && relative_from(s, idx - 1, p, anchor);
        }
        case Combinator::Descendant:
            for (ElementHandle p = dom.parent(e); p; p = dom.parent(p))
                if (relative_from(s, idx - 1, p, anchor)) return true;
            return false;
        case Combinator::NextSibling: {
            ElementHandle p = dom.previous_sibling(e);
            return p && relative_from(s, idx - 1, p, anchor);
        }
        case Combinator::SubsequentSibling:
            for (ElementHandle p = dom.previous_sibling(e); p; p = dom.previous_sibling(p))
                if (relative_from(s, idx - 1, p, anchor)) return true;
            return false;
        case Combinator::None: return false;
        }
        return false;
    }

    template <typename F> bool any_descendant(ElementHandle e, F f)
    {
        for (ElementHandle c = dom.first_child(e); c; c = dom.next_sibling(c)) {
            if (f(c) || any_descendant(c, f))
                return true;
        }
        return false;
    }

    bool has(const SelectorList &l, ElementHandle anchor)
    {
        if (++depth > 200) { depth--; return false; }
        bool found = false;
        for (const ComplexSelector &s : l.items) {
            if (s.compounds.empty())
                continue;
            size_t last = s.compounds.size() - 1;
            auto test = [&](ElementHandle x) { return relative_from(s, last, x, anchor); };
            bool sibling = s.leading == Combinator::NextSibling || s.leading == Combinator::SubsequentSibling;
            if (!sibling) {
                found = any_descendant(anchor, test);
            } else {
                for (ElementHandle sib = dom.next_sibling(anchor); sib && !found; sib = dom.next_sibling(sib))
                    found = test(sib) || any_descendant(sib, test);
            }
            if (found)
                break;
        }
        depth--;
        return found;
    }
};

} // namespace

bool matches(const ComplexSelector &selector, ElementHandle element, const MatchContext &context, PseudoElement pseudo)
{
    if (selector.pseudo_element != pseudo)
        return false;
    Matcher m { context, context.dom };
    return m.match_complex(selector, element);
}

bool matches(const SelectorList &list, ElementHandle element, const MatchContext &context, PseudoElement pseudo)
{
    for (const ComplexSelector &s : list.items)
        if (matches(s, element, context, pseudo))
            return true;
    return false;
}

bool matches_compound(const Compound &compound, ElementHandle element, const MatchContext &context)
{
    Matcher m { context, context.dom };
    return m.compound(element, compound);
}

} // namespace veyra::css

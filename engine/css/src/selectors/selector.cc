/* See selector.h */
#include "selector.h"

#include <algorithm>

namespace veyra::css {

bool ANPlusB::matches(int index) const
{
    /* index = a*n + b for some n >= 0 */
    if (a == 0)
        return index == b;
    long long diff = static_cast<long long>(index) - b;
    return diff % a == 0 && diff / a >= 0;
}

void ANPlusB::serialize(std::string &out) const
{
    if (a == 2 && b == 1) { out += "odd"; return; }
    if (a == 2 && b == 0) { out += "even"; return; }
    if (a == 0) { out += std::to_string(b); return; }
    if (a == 1) out += "n";
    else if (a == -1) out += "-n";
    else out += std::to_string(a) + "n";
    if (b > 0) out += "+" + std::to_string(b);
    else if (b < 0) out += std::to_string(b);
}

uint32_t add_specificity(uint32_t a, uint32_t b)
{
    uint32_t ids = std::min(1023u, specificity_ids(a) + specificity_ids(b));
    uint32_t cl = std::min(1023u, specificity_classes(a) + specificity_classes(b));
    uint32_t ty = std::min(1023u, specificity_types(a) + specificity_types(b));
    return (ids << 20) | (cl << 10) | ty;
}

uint32_t SelectorList::max_specificity() const
{
    uint32_t m = 0;
    for (const ComplexSelector &s : items)
        m = std::max(m, s.specificity);
    return m;
}

namespace {

void ident_escape(std::string_view s, std::string &out)
{
    for (size_t i = 0; i < s.size(); i++) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        bool plain = c >= 0x80 || c == '-' || c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                     (c >= 'A' && c <= 'Z');
        if (c < 0x20 || c == 0x7f || (i == 0 && c >= '0' && c <= '9')) {
            char buf[12];
            std::snprintf(buf, sizeof buf, "\\%x ", c);
            out += buf;
        } else if (!plain) {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
}

void string_escape(std::string_view s, std::string &out)
{
    out.push_back('"');
    for (char c : s) {
        if (c == '"' || c == '\\')
            out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
}

const char *combinator_text(Combinator c)
{
    switch (c) {
    case Combinator::Child: return " > ";
    case Combinator::NextSibling: return " + ";
    case Combinator::SubsequentSibling: return " ~ ";
    default: return " ";
    }
}

void serialize_component(const Component &c, std::string &out)
{
    switch (c.type) {
    case Component::Type::Universal: out += "*"; break;
    case Component::Type::TagName: ident_escape(c.name, out); break;
    case Component::Type::Id: out.push_back('#'); ident_escape(c.name, out); break;
    case Component::Type::Class: out.push_back('.'); ident_escape(c.name, out); break;
    case Component::Type::Nesting: out += "&"; break;
    case Component::Type::Attribute: {
        out.push_back('[');
        ident_escape(c.name, out);
        static const char *const ops[] = { "", "=", "~=", "*=", "|=", "^=", "$=" };
        out += ops[static_cast<int>(c.match)];
        if (c.match != AttrMatch::Has)
            string_escape(c.value, out);
        if (c.case_insensitive) out += " i";
        if (c.case_sensitive) out += " s";
        out.push_back(']');
        break;
    }
    case Component::Type::PseudoClass:
    case Component::Type::PseudoElement: {
        out += c.type == Component::Type::PseudoElement ? "::" : ":";
        out += pseudo_type_name(c.pseudo);
        bool nth = c.pseudo == PseudoType::NthChild || c.pseudo == PseudoType::NthLastChild ||
                   c.pseudo == PseudoType::NthOfType || c.pseudo == PseudoType::NthLastOfType;
        if (nth || c.list || !c.args.empty() || !c.name.empty()) {
            out.push_back('(');
            if (nth) {
                c.nth.serialize(out);
                if (c.list) { out += " of "; serialize(*c.list, out); }
            } else if (c.list) {
                serialize(*c.list, out);
            } else if (!c.args.empty()) {
                for (size_t i = 0; i < c.args.size(); i++) {
                    if (i) out += c.pseudo == PseudoType::Lang ? ", " : " ";
                    if (c.pseudo == PseudoType::Lang) string_escape(c.args[i], out);
                    else ident_escape(c.args[i], out);
                }
            } else {
                ident_escape(c.name, out);
            }
            out.push_back(')');
        }
        break;
    }
    }
}

} // namespace

void serialize(const ComplexSelector &s, std::string &out)
{
    if (s.leading == Combinator::Child) out += "> ";
    else if (s.leading == Combinator::NextSibling) out += "+ ";
    else if (s.leading == Combinator::SubsequentSibling) out += "~ ";
    for (size_t i = 0; i < s.compounds.size(); i++) {
        const Compound &c = s.compounds[i];
        if (i)
            out += combinator_text(c.combinator);
        for (size_t k = 0; k < c.parts.size(); k++) {
            const Component &p = c.parts[k];
            /* a universal selector followed by a pseudo-element is left out: *::before is ::before */
            if (p.type == Component::Type::Universal && k + 1 < c.parts.size() && c.parts[k + 1].type == Component::Type::PseudoElement)
                continue;
            serialize_component(p, out);
        }
    }
}

void serialize(const SelectorList &l, std::string &out)
{
    for (size_t i = 0; i < l.items.size(); i++) {
        if (i)
            out += ", ";
        serialize(l.items[i], out);
    }
}

std::string serialize(const SelectorList &l)
{
    std::string out;
    serialize(l, out);
    return out;
}

} // namespace veyra::css

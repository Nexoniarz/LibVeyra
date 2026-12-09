/* Parsed selectors (selectors-4, css-nesting-1).
 *
 * A complex selector is stored left to right as compounds, each with the combinator that
 * joins it to the one before. Matching runs right to left. :is(), :not(), :has() and
 * :nth-child(an+b of S) hold selector lists; `&` holds the enclosing rule's list. */
#pragma once

#include "pseudo.gen.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace veyra::css {

struct SelectorList;

struct ANPlusB {
    int a = 0, b = 0;
    bool matches(int index) const; /* index counts from 1 */
    void serialize(std::string &out) const;
};

enum class AttrMatch : uint8_t {
    Has,               /* [att] */
    Exact,             /* [att=val] */
    ContainsWord,      /* [att~=val] */
    ContainsString,    /* [att*=val] */
    StartsWithSegment, /* [att|=val] */
    StartsWithString,  /* [att^=val] */
    EndsWithString,    /* [att$=val] */
};

struct Component {
    enum class Type : uint8_t { Universal, TagName, Id, Class, Attribute, PseudoClass, PseudoElement, Nesting };

    Type type = Type::Universal;
    AttrMatch match = AttrMatch::Has;
    bool case_insensitive = false;        /* [att=val i] */
    bool case_sensitive = false;          /* [att=val s] */
    PseudoType pseudo = PseudoType::Unknown;
    std::string name;                     /* tag (lowercased), id, class, attribute, or a pseudo's ident argument */
    std::string value;                    /* attribute value */
    std::vector<std::string> args;        /* :lang() ranges, ::part() names */
    ANPlusB nth;
    std::shared_ptr<const SelectorList> list; /* :is :where :not :has :nth-child(of) ; & : the parent rule's */
};

enum class Combinator : uint8_t { None, Descendant, Child, NextSibling, SubsequentSibling };

struct Compound {
    Combinator combinator = Combinator::None; /* to the compound before it (left); None for the first */
    std::vector<Component> parts;
};

struct ComplexSelector {
    std::vector<Compound> compounds;     /* left to right */
    Combinator leading = Combinator::None; /* relative selectors (:has, nesting): to the anchor element */
    uint32_t specificity = 0;            /* ids << 20 | classes << 10 | types, each capped at 1023 */
    PseudoElement pseudo_element = PseudoElement::None; /* the pseudo-element it styles, if any */
    bool contains_nesting = false;       /* has & */

    const Compound &rightmost() const { return compounds.back(); }
};

struct SelectorList {
    std::vector<ComplexSelector> items;
    uint32_t max_specificity() const;
};

constexpr uint32_t specificity_ids(uint32_t s) { return s >> 20; }
constexpr uint32_t specificity_classes(uint32_t s) { return (s >> 10) & 1023; }
constexpr uint32_t specificity_types(uint32_t s) { return s & 1023; }
uint32_t add_specificity(uint32_t a, uint32_t b);

void serialize(const ComplexSelector &s, std::string &out);
void serialize(const SelectorList &l, std::string &out);
std::string serialize(const SelectorList &l);

} // namespace veyra::css

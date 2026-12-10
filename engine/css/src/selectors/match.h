/* Matching selectors against elements of a host's document. The engine never holds a DOM:
 * the host (Loguia's node tree, a browser's DOM) implements MatchDom, a handful of read-only
 * queries on element handles. */
#pragma once

#include "selector.h"

#include <cstdint>
#include <functional>
#include <string_view>
#include <unordered_map>

namespace veyra::css {

using ElementHandle = const void *;

/* what a host knows about an element that selectors ask about, as bits */
enum ElementState : uint32_t {
    kStateHover = 1u << 0,
    kStateActive = 1u << 1,
    kStateFocus = 1u << 2,
    kStateFocusVisible = 1u << 3,
    kStateFocusWithin = 1u << 4,
    kStateVisited = 1u << 5, /* hosts that care about privacy never set this */
    kStateLink = 1u << 6,
    kStateChecked = 1u << 7,
    kStateIndeterminate = 1u << 8,
    kStateDisabled = 1u << 9,
    kStateEnabled = 1u << 10,
    kStateRequired = 1u << 11,
    kStateOptional = 1u << 12,
    kStateReadOnly = 1u << 13,
    kStateReadWrite = 1u << 14,
    kStatePlaceholderShown = 1u << 15,
    kStateTarget = 1u << 16,
    kStateDefault = 1u << 17,
    kStateValid = 1u << 18,
    kStateInvalid = 1u << 19,
    kStateInRange = 1u << 20,
    kStateOutOfRange = 1u << 21,
    kStateAutofill = 1u << 22,
    kStateFullscreen = 1u << 23,
    kStateModal = 1u << 24,
    kStatePopoverOpen = 1u << 25,
    kStateOpen = 1u << 26,
    kStateUserValid = 1u << 27,
    kStateUserInvalid = 1u << 28,
    kStateUndefinedCustom = 1u << 29, /* a custom element not yet defined: :defined fails */
};

class MatchDom {
public:
    virtual ~MatchDom() = default;
    /* element relations; elements only (no text or comments) */
    virtual ElementHandle parent(ElementHandle e) const = 0;
    virtual ElementHandle previous_sibling(ElementHandle e) const = 0;
    virtual ElementHandle next_sibling(ElementHandle e) const = 0;
    virtual ElementHandle first_child(ElementHandle e) const = 0;
    /* names: lowercase for HTML elements */
    virtual std::string_view local_name(ElementHandle e) const = 0;
    virtual std::string_view id(ElementHandle e) const = 0;
    virtual bool has_class(ElementHandle e, std::string_view name) const = 0;
    /* every class of the element, for the rule index */
    virtual void for_each_class(ElementHandle e, const std::function<void(std::string_view)> &fn) const = 0;
    /* an attribute's value by lowercase name; false if absent */
    virtual bool attribute(ElementHandle e, std::string_view name, std::string_view &value) const = 0;
    /* an element or non-empty text child: what :empty looks at */
    virtual bool has_content(ElementHandle e) const = 0;
    virtual uint32_t states(ElementHandle) const { return 0; }
    virtual bool is_html(ElementHandle) const { return true; }
    virtual bool is_rtl(ElementHandle) const { return false; } /* :dir(rtl) */
};

class AncestorFilter;

/* element -> its position among its siblings (1-based), from the start and from the end: what :nth-child()
   and :nth-last-child() without `of S` count. A caller styling many elements keeps one so each index is
   found once (from its neighbour's) instead of by walking the siblings for every rule. */
struct SiblingIndexCache {
    std::unordered_map<ElementHandle, int> from_start, from_end;
    void clear() { from_start.clear(); from_end.clear(); }
};

struct MatchContext {
    const MatchDom &dom;
    ElementHandle scope = nullptr; /* what :scope and a top-level & match; null: the root element */
    bool quirks = false;           /* tag names compare case-insensitively even outside HTML */
    /* the element's ancestors' tags, ids and classes (bloom.h), when the caller keeps them: rules whose
       ancestor compounds want something absent are skipped before matching */
    const AncestorFilter *filter = nullptr;
    SiblingIndexCache *sibling_index = nullptr;
};

/* Does the element match the selector, as the subject of `pseudo` (None: the element itself)?
   A selector with a pseudo-element matches only when asked for that pseudo-element. */
bool matches(const ComplexSelector &selector, ElementHandle element, const MatchContext &context,
             PseudoElement pseudo = PseudoElement::None);
bool matches(const SelectorList &list, ElementHandle element, const MatchContext &context,
             PseudoElement pseudo = PseudoElement::None);

/* Just the compound at the right end of the selector: for a rule index to confirm its key */
bool matches_compound(const Compound &compound, ElementHandle element, const MatchContext &context);

} // namespace veyra::css

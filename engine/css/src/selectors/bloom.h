/* An ancestor filter: a counting Bloom filter of the tags, ids and classes of the element being styled's
 * ancestors, kept by the style engine as it walks the tree top-down. A rule records hashes of what its
 * descendant / child compounds require of ancestors; when one of them is absent from the filter, no
 * ancestor can match and the rule is skipped without running the matcher. False positives only cost a
 * match; there are no false negatives (tag names are hashed lowercased on both sides). */
#pragma once

#include "match.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace veyra::css {

enum class FilterKind : uint8_t { Tag = 1, Id = 2, Class = 3 };

/* FNV-1a over the kind and the name (tags folded to lowercase) */
inline uint32_t filter_hash(FilterKind kind, std::string_view name)
{
    uint32_t h = 2166136261u ^ uint32_t(kind);
    h *= 16777619u;
    for (char c : name) {
        if (kind == FilterKind::Tag && c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        h ^= uint8_t(c);
        h *= 16777619u;
    }
    return h ? h : 1;
}

class AncestorFilter {
public:
    static constexpr unsigned kBits = 12;
    void add(uint32_t h) { change(h, 1); }
    void remove(uint32_t h) { change(h, -1); }
    bool may_contain(uint32_t h) const { return counts_[slot1(h)] && counts_[slot2(h)]; }
    /* an element's tag, id and classes, as it becomes an ancestor (pushes them) or stops being one */
    void push(const MatchDom &dom, ElementHandle e) { each(dom, e, 1); }
    void pop(const MatchDom &dom, ElementHandle e) { each(dom, e, -1); }

private:
    static size_t slot1(uint32_t h) { return h & ((1u << kBits) - 1); }
    static size_t slot2(uint32_t h) { return (h >> kBits) & ((1u << kBits) - 1); }
    void change(uint32_t h, int d)
    {
        /* a counter that saturates stays: it can no longer be taken out safely */
        for (size_t s : { slot1(h), slot2(h) }) {
            uint8_t &c = counts_[s];
            if (c == 255) continue;
            c = uint8_t(c + d);
        }
    }
    void each(const MatchDom &dom, ElementHandle e, int d)
    {
        change(filter_hash(FilterKind::Tag, dom.local_name(e)), d);
        std::string_view id = dom.id(e);
        if (!id.empty()) change(filter_hash(FilterKind::Id, id), d);
        dom.for_each_class(e, [&](std::string_view c) { change(filter_hash(FilterKind::Class, c), d); });
    }
    std::array<uint8_t, 1u << kBits> counts_ {};
};

} // namespace veyra::css

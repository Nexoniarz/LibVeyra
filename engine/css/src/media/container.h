/* @container (css-conditional-5): parsing the prelude, choosing each query's container among
 * an element's ancestors, evaluating the size features against it. Ours.
 *
 * Supported: [<name>]? followed by `not`/`and`/`or` combinations of (width), (min-width: 400px),
 * (400px <= width < 800px), (height), (inline-size), (block-size), (aspect-ratio), (orientation),
 * and nested parentheses. style() and scroll-state() queries are false (nothing to ask yet). */
#pragma once

#include "../selectors/match.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace veyra::css {

struct ContainerInfo {
    bool size = false, inline_size = false;  /* container-type */
    std::vector<std::string> names;          /* container-name */
    double width = -1, height = -1;          /* content box, px; negative: not known */
    bool vertical = false;                   /* a vertical writing mode */
    double font_size = 16, root_font_size = 16;
    double viewport_w = 0, viewport_h = 0;
};

/* the element's info; false for one that isn't styled */
using ContainerLookup = std::function<bool(ElementHandle element, ContainerInfo &out)>;

struct ContainerNode;

/* one @container prelude: queries separated by commas, true when any is */
struct ContainerQuerySet {
    struct Query {
        std::string name;                       /* empty: any container */
        std::shared_ptr<const ContainerNode> condition; /* null: a name alone */
        unsigned axes = 0;                     /* the axes its features read: 1 width, 2 height, 4 inline-size, 8 block-size */
    };
    std::vector<Query> queries;
};

/* nullopt: the prelude is invalid (the rule is dropped) */
std::optional<ContainerQuerySet> parse_container_query_set(std::string_view prelude);

/* does the set hold for an element: each query's container is searched from `start` up */
bool container_query_set_matches(const ContainerQuerySet &set, ElementHandle start, const MatchDom &dom,
                                 const ContainerLookup &lookup);

} // namespace veyra::css

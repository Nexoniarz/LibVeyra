/* Container queries (css-conditional-5 4): parsing @container's prelude,
 * choosing each query's container among an element's ancestors, and
 * evaluating the query against it.
 *
 * Ported from Chromium's Blink at 281b1cd8e528 (BSD-3-Clause:
 * engine/css/LICENSE.chromium):
 *   parser/container_query_parser.cc  ContainerQueryParser, its size and
 *     scroll-state feature sets (Copyright 2021 The Chromium Authors)
 *   container_selector.cc  which features need which container-type
 *   container_query_evaluator.cc  the container search and evaluation
 * Ours: style() features compare the container's custom property with the
 * text written (Blink's style queries go through its LGPL computed style);
 * ContainerInfo, what the caller knows about each element.
 *
 * Without layout, a container's size is what its computed width and height
 * give when they're fixed lengths; otherwise a size query is unknown (so
 * false) until there's a layout to ask. scroll-state() is false but for
 * `none`: nothing scrolls yet. anchored() is unknown. */
#pragma once

#include "../selectors/match.h"
#include "conditional.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aperture::css {

/* What the cascade's caller knows about an element as a query container:
   its computed container-type and container-name, its content box when
   known, its writing mode, fonts and custom properties */
struct ContainerInfo {
    bool size = false, inline_size = false, scroll_state = false; /* container-type */
    std::vector<std::string> names;                                /* container-name */
    std::optional<double> width, height;                           /* px; nullopt: not known yet */
    bool vertical = false;                                         /* a vertical writing mode */
    double font_size = 16, root_font_size = 16;
    /* a custom property's computed value (its text); nullopt: none, or the
       guaranteed-invalid value */
    std::function<std::optional<std::string>(std::string_view name)> custom;
};

/* the element's info, false for an element there's none for (not styled) */
using ContainerLookup = std::function<bool(ElementHandle element, ContainerInfo &out)>;

/* one <container-query>: [<container-name>]? <container-condition>? */
struct ContainerQuery {
    std::string name;              /* empty: any container */
    ConditionalNodePtr condition;  /* nullptr: none (a name alone) */
    /* what the container must be (ContainerSelector) */
    enum Axis : uint8_t { Horizontal = 1, Vertical = 2, Inline = 4, Block = 8 };
    uint8_t axes = 0; /* physical (Horizontal, Vertical) and logical (Inline, Block) */
    bool scroll_state = false;
    std::string serialize() const;
};

/* @container's prelude: queries separated by commas, true when any is */
struct ContainerQuerySet {
    std::vector<ContainerQuery> queries;
    std::string serialize() const;
};

/* nullopt: the prelude is invalid (the rule is dropped) */
std::optional<ContainerQuerySet> parse_container_query_set(std::string_view prelude);

/* whether set holds for an element: each query's container is searched for
   from start (the element's parent, or the originating element of a
   pseudo-element) up */
bool container_query_set_matches(const ContainerQuerySet &set, ElementHandle start, const MatchDom &dom,
                                 const ContainerLookup &lookup);

} // namespace aperture::css

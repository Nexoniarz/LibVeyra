/* Scroll-driven animations (scroll-animations-1): animation-timeline: scroll(), view() and named
 * timelines (scroll-timeline-name, view-timeline-name), with animation-range over the timeline's
 * named ranges (cover, contain, entry, exit, entry-crossing, exit-crossing).
 *
 * The engine does not scroll; the host does. It hands the StyleEngine a ScrollSource that answers
 * where each scroll container is scrolled to and where a subject box sits in its scroller's content,
 * and restyles when a scroll offset changes. LayoutScrollSource (layout/scroll_source.h) answers from a
 * layout tree. Ours, after the spec; the model (a timeline resolved per animation, progress from the
 * scroll offset within the attachment range) is Blink's ScrollTimeline / ViewTimeline. */
#pragma once

#include "../compute/computed.h"
#include "../selectors/match.h"

#include <functional>

namespace veyra::css {

struct ScrollerGeometry {
    double scroll_x = 0, scroll_y = 0;   /* the current scroll offset */
    double max_x = 0, max_y = 0;         /* the scroll range: content size minus the scrollport's */
    double client_w = 0, client_h = 0;   /* the scrollport's size */
};

struct TimelineBox {
    double x = 0, y = 0, w = 0, h = 0;
};

class ScrollSource {
public:
    virtual ~ScrollSource() = default;
    /* e's scrollport, false if e is not a scroll container the host knows */
    virtual bool scroller(ElementHandle e, ScrollerGeometry &out) const = 0;
    /* subject's border box in scroller's content coordinates (as at scroll offset 0) */
    virtual bool box_in(ElementHandle subject, ElementHandle scroller, TimelineBox &out) const = 0;
};

/* what the resolver needs from the engine: the tree and the styles computed so far */
struct TimelineContext {
    const MatchDom *dom = nullptr;
    const ScrollSource *source = nullptr;
    std::function<const ComputedStyle *(ElementHandle)> style;
};

/* the progress of an animation on `e` with this timeline (one <single-animation-timeline>) and range:
   0 at the range start, 1 at its end (outside 0..1 before and after it). False when the timeline is
   inactive (none, no scroller, an unknown name, a zero range). */
bool timeline_progress(const TimelineContext &cx, ElementHandle e, const Value &timeline, const Value &range_start,
                       const Value &range_end, double &progress);

/* animation-trigger: is the timeline trigger `name` that e sees active? It is declared (timeline-trigger-name)
   on e or an ancestor, or on the one descendant of an ancestor whose trigger-scope names it. It activates
   when its source timeline's progress enters the activation range and stays active until it leaves the
   active range (auto: the activation range). `was_active` is the state last seen. An auto source (the
   document timeline) is always active, none never. False when no trigger of that name is in scope. */
bool trigger_active(const TimelineContext &cx, ElementHandle e, const std::string &name, bool was_active, bool &active);

/* is the timeline scroll-driven (not auto, the document's time)? */
bool scroll_driven(const Value &timeline);

} // namespace veyra::css

/* A ScrollSource (style/timeline.h) answered from a layout tree: scroll containers are the boxes whose
 * overflow is not visible or clip, plus the root, which scrolls the viewport. The host says where each
 * is scrolled to (scroll_to, clamped to the range); the range is the content's extent past the
 * scrollport. Lay out again, and build a new source, when the tree's geometry changes. Ours. */
#pragma once

#include "layout.h"
#include "../style/timeline.h"

#include <unordered_map>

namespace veyra::css {

class LayoutScrollSource : public ScrollSource {
public:
    LayoutScrollSource(const LayoutBox &root, double viewport_width, double viewport_height);
    void scroll_to(ElementHandle scroller, double x, double y);
    bool scroller(ElementHandle e, ScrollerGeometry &out) const override;
    bool box_in(ElementHandle subject, ElementHandle scroller, TimelineBox &out) const override;

private:
    struct Port {
        double x = 0, y = 0, w = 0, h = 0; /* the scrollport (the padding box; the viewport for the root) */
        double max_x = 0, max_y = 0;
        double sx = 0, sy = 0;
    };
    void index(const LayoutBox &b);
    std::unordered_map<ElementHandle, const LayoutBox *> boxes_;
    mutable std::unordered_map<ElementHandle, Port> ports_;
    ElementHandle root_ = nullptr;
    double vw_, vh_;
    bool port_of(ElementHandle e, Port *&out) const;
};

} // namespace veyra::css

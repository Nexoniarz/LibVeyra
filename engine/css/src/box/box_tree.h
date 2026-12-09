/* The box tree of a document, built from the style pass (docs/box-tree.md,
 * Steps 2 and 3). Rebuilt whole on each update for now. */
#pragma once

#include "../style/style_engine.h"
#include "box.h"

#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace aperture::css {

class BoxTree {
  public:
    /* the boxes of doc, from engine's styles (updated for doc already) */
    void build(const ap_doc *doc, const StyleEngine &engine, const ComputeContext &ctx = {});

    Box *view() const { return view_; }
    /* an element's (or text node's) first box; nullptr when it has none */
    Box *box_of(const ap_node *n) const;
    size_t size() const { return boxes_.size(); }

    /* the tree as indented text (kind, element or pseudo-element, flags,
       text), for tests and AP_CSS_BOXTREE */
    std::string dump() const;
    /* what's wrong with the tree's invariants (parent and sibling links,
       block containers' children all block-level or all inline-level,
       inline boxes holding only inline content), one line each; empty
       when nothing is */
    std::vector<std::string> check() const;

  private:
    friend class BoxBuilder;
    Box *make(BoxKind kind, uint32_t flags, const ap_node *node, std::shared_ptr<const ComputedStyle> style);

    std::deque<Box> boxes_; /* a deque: boxes stay put */
    Box *view_ = nullptr;
    std::unordered_map<const ap_node *, Box *> by_node_;
};

} // namespace aperture::css

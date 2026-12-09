/* The document's style pass: every element's computed style and its
 * pseudo-elements', top-down, as the box tree needs them (docs/box-tree.md,
 * Step 1).
 *
 * Ours. Each element is cascaded (cascade/, with the ancestor bloom
 * filter, its presentational hints and style="") and computed (compute/,
 * with its place among its siblings and a ContainerLookup over the
 * ancestors styled so far, for @container). The RuleSet and the @property
 * and @function registries are kept until the sheets change. */
#pragma once

#include "../cascade/function_registry.h"
#include "../cascade/property_registry.h"
#include "../cascade/rule_set.h"
#include "../compute/computed.h"
#include "../doc_dom.h"

#include <aperture/doc/doc.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace aperture::css {

/* the pseudo-elements the style pass styles, in ElementStyle::pseudo */
enum class StyledPseudo : uint8_t {
    Before, After, Marker, FirstLetter, FirstLine, Placeholder, FileSelectorButton, Backdrop, Count
};
PseudoElement pseudo_element(StyledPseudo p);

struct ElementStyle {
    std::shared_ptr<const ComputedStyle> style;
    /* nullptr where no rule styles the pseudo-element (::marker: always for
       a list item, by the UA sheet) */
    std::array<std::shared_ptr<const ComputedStyle>, size_t(StyledPseudo::Count)> pseudo;
    const ComputedStyle *pseudo_style(StyledPseudo p) const { return pseudo[size_t(p)].get(); }
};

struct StyleEngineConfig {
    ComputeContext compute;   /* the viewport, the preferred color scheme */
    MediaValues media;        /* what @media is evaluated against */
    /* :hover, :focus... as DocState bits (the shell knows them) */
    std::function<uint32_t(const ap_node *)> states;
    bool presentational_hints = true;
};

class StyleEngine {
  public:
    explicit StyleEngine(StyleEngineConfig config = {});

    /* the author's (and user's) sheets, in order; the UA sheets come first
       on their own. The RuleSet is rebuilt on the next update. */
    void set_sheets(std::vector<SheetInput> sheets, RuleConditions conditions = {});
    void set_config(StyleEngineConfig config);

    /* styles every element of doc, from scratch */
    void update(const ap_doc *doc);

    /* el's styles after the last update; nullptr for an element not styled
       (not an element, or not in the document then) */
    const ElementStyle *get(const ap_node *el) const;
    const ComputedStyle *style(const ap_node *el) const;
    const ComputedStyle *root_style() const { return root_.get(); }
    const RuleSet &rules() const { return rules_; }

  private:
    void rebuild_rules(bool quirks);
    void element(const ap_node *el, const std::shared_ptr<const ComputedStyle> &parent, WritingDirection direction,
                 bool in_visited_link);

    StyleEngineConfig config_;
    std::vector<SheetInput> sheets_;
    RuleConditions conditions_;
    bool rules_dirty_ = true;
    bool rules_quirks_ = false;
    RuleSet rules_;
    PropertyRegistry registry_;
    FunctionRegistry functions_;

    /* per update */
    std::unique_ptr<DocDom> dom_;
    std::unique_ptr<MatchContext> match_;
    AncestorFilter ancestors_;
    ContainerLookup containers_;
    const ap_doc *doc_ = nullptr;
    std::shared_ptr<const ComputedStyle> root_;
    std::unordered_map<const ap_node *, ElementStyle> styles_;
};

} // namespace aperture::css

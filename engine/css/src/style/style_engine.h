/* Styles a whole document: every element's computed style, and its pseudo-elements',
 * top-down. This is the engine's front door: give it a MatchDom (the host's read-only
 * view of its tree), the sheets, and the device, and read computed styles back.
 *
 * The UA sheet is built in (style/ua_sheet.cc). Author sheets are the caller's, already
 * parsed (parse_stylesheet with check_declaration as the check) and kept alive by the
 * caller. Pseudo-element styles exist only where a rule matched them; the caller decides
 * whether e.g. ::before generates a box (content). */
#pragma once

#include "animation.h"
#include "timeline.h"
#include "../cascade/cascade.h"
#include "../compute/computed.h"
#include "../media/media_query.h"
#include "../selectors/bloom.h"

#include <array>
#include <bitset>
#include <memory>
#include <unordered_map>
#include <vector>

namespace veyra::css {

enum class StyledPseudo : uint8_t { Before, After, Marker, FirstLine, FirstLetter, Placeholder, Selection, Backdrop, Count };
PseudoElement pseudo_element_of(StyledPseudo p);

class StyleEngine;

struct ElementStyle {
    std::shared_ptr<const ComputedStyle> style;
    /* a pseudo-element's style where a rule matched it, else null. ::before, ::after and ::marker (which
       layout reads) are computed with the element; the others on the first pseudo_style() call. Read them
       through pseudo_style(). */
    const ComputedStyle *pseudo_style(StyledPseudo p) const;
    mutable std::array<std::shared_ptr<const ComputedStyle>, size_t(StyledPseudo::Count)> pseudo;
    /* which properties a declaration (or an animation or transition) gave the element itself */
    std::bitset<kPropertyCount> declared;

private:
    friend class StyleEngine;
    const StyleEngine *engine = nullptr;
    ElementHandle element = nullptr;
    mutable uint8_t lazy = 0;          /* pseudos (bit per StyledPseudo) not resolved yet */
    double cq_w = -1, cq_h = -1;       /* the container sizes it was styled with */
    bool vertical = false, rl = false, rtl = false; /* its writing context */
};

struct StyleConfig {
    MediaValues media;       /* what @media sees */
    ComputeContext compute;  /* the viewport and color scheme for units and light-dark() */
    bool use_ua_sheet = true;
};

class StyleEngine {
public:
    explicit StyleEngine(const MatchDom &dom, StyleConfig config = {});
    ~StyleEngine();

    /* the author (and user) sheets, in order. The rule set is rebuilt on the next update. */
    void set_sheets(std::vector<SheetInput> sheets);
    void set_config(StyleConfig config); /* viewport or scheme changed */
    const StyleConfig &config() const { return config_; }
    /* the author (and user) sheets as set_sheets gave them: layout reads their @page rules */
    const std::vector<SheetInput> &sheets() const { return sheets_; }

    /* the content-box sizes layout measured for the elements that are size containers; @container
       size queries read them (a fixed-length width and height stand in until there are any) */
    using ContainerSizes = std::unordered_map<ElementHandle, std::pair<double, double>>;
    void set_container_sizes(ContainerSizes sizes) { container_sizes_ = std::move(sizes); }
    const ContainerSizes &container_sizes() const { return container_sizes_; }

    /* animations and transitions: the clock in milliseconds. Restyle (update) after changing it;
       animating() says whether anything is still running (restyle again next frame). */
    void set_time(double ms) { animator_.set_time(ms); }
    /* scroll-driven animations read scroll offsets and boxes from here (timeline.h); restyle after
       a scroll. Null (the default) leaves them inactive. The source must outlive its use. */
    void set_scroll_source(const ScrollSource *source);
    bool animating() const { return animator_.animating(); }
    bool animating(ElementHandle e) const { return animator_.animating(e); } /* this element's still move */
    /* animationstart / -iteration / -end / -cancel and transitionrun / -start / -end / -cancel since the last
       call, in order (take them after each restyle) */
    std::vector<AnimationEvent> take_animation_events() { return animator_.take_events(); }

    /* styles root and everything under it from scratch */
    void update(ElementHandle root);

    /* restyles only e and what is under it, against its parent's current style. For a change that
       reaches no further than the subtree: e's own classes, attributes or states, or its descendants'.
       A change that selectors can see in siblings (+, ~, :nth-child, :has) needs the parent restyled
       instead. e may be new (not styled yet) as long as its parent is. Falls back to update(e) when e
       has no styled parent. */
    void update_subtree(ElementHandle e);

    const ElementStyle *get(ElementHandle e) const;
    /* was the property declared for e, or (for an inherited property) for the ancestor it inherits it from?
       False when it holds its initial value or the user-agent sheet's. */
    bool declared(ElementHandle e, PropertyId id) const;
    /* drops what the engine keeps for an element that is gone (its styles, transitions, animations); call it
       before the handle may be reused */
    void forget(ElementHandle e);
    /* a lazily resolved pseudo-element style (ElementStyle::pseudo_style) */
    std::shared_ptr<const ComputedStyle> compute_pseudo(const ElementStyle &es, StyledPseudo p) const;
    const ComputedStyle *style(ElementHandle e) const;
    const RuleSet &rules() const { return rules_; }
    size_t styled_count() const { return styles_.size(); }

private:
    void rebuild();
    TimelineContext timeline_context() const; /* for timelines and triggers, over the styles so far */
    /* recent siblings' cascades and styles: an element with the same cascade under the same parent takes
       the same computed style (style sharing) */
    struct ShareSlot {
        struct Entry {
            CascadedStyle cascaded;
            std::shared_ptr<const ComputedStyle> style;
        };
        static constexpr size_t kSize = 16;
        std::vector<Entry> entries; /* up to kSize, replaced round-robin */
        size_t next = 0;
        const Entry *find(const CascadedStyle &c) const;
        void add(const CascadedStyle &c, const std::shared_ptr<const ComputedStyle> &style);
    };
    void element(ElementHandle e, const std::shared_ptr<const ComputedStyle> &parent, ShareSlot *sibling = nullptr);
    size_t shared_count_ = 0;

public:
    /* how many elements took a sibling's style in the last update (for tests and tuning) */
    size_t shared_count() const { return shared_count_; }

private:
    /* the size an element offers its descendants' container units, if it is a query container */
    void container_extent(ElementHandle e, const ComputedStyle &st, double &w, double &h) const;
    double cq_w_ = -1, cq_h_ = -1; /* for the element being styled */
    bool uses_cq_ = false;
    PropertyRegistry registry_;
    const ScrollSource *scroll_source_ = nullptr;
    ElementHandle timeline_self_ = nullptr;           /* the element being styled, and its style before */
    const ComputedStyle *timeline_self_style_ = nullptr; /* animations, for its own named timelines */
    AncestorFilter filter_; /* the ancestors of the element being styled */
    SiblingIndexCache sibling_index_; /* :nth-child positions, for one update */
    void seed_filter(ElementHandle e);
    FunctionRegistry functions_;

public:
    /* a computed value used container units: layout must settle the container sizes, as for @container */
    bool uses_container_units() const { return uses_cq_; }
    bool needs_container_sizes() const { return uses_cq_ || rules_.has_container_rules(); }

private:

    const MatchDom &dom_;
    StyleConfig config_;
    std::vector<SheetInput> sheets_;
    std::unique_ptr<StyleSheet> ua_;
    RuleSet rules_;
    bool dirty_ = true;
    std::unordered_map<ElementHandle, ElementStyle> styles_;
    std::unordered_map<ElementHandle, std::unique_ptr<DeclBlock>> inline_;
    std::shared_ptr<const ComputedStyle> root_;
    ContainerSizes container_sizes_;
    Animator animator_;
};

} // namespace veyra::css

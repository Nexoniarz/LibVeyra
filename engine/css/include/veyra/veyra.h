/* LibVeyra: the whole CSS engine behind one small class.
 *
 *   1. Implement veyra::css::MatchDom: a handful of read-only questions about your tree
 *      (parent, siblings, tag, id, classes, attributes).
 *   2. Hand the engine stylesheet text, tell it the viewport, call restyle(root).
 *   3. Ask for computed styles: as CSS text (computed(el, "margin-top")) or as typed values.
 *
 *   struct MyDom : veyra::css::MatchDom { ... };
 *   MyDom dom;
 *   veyra::Engine engine(dom);
 *   engine.add_stylesheet("p { color: red; margin: 1em }");
 *   engine.set_viewport(1280, 800);
 *   engine.restyle(root);
 *   std::string c = engine.computed(some_element, "color");   // "rgb(255, 0, 0)"
 *
 * Re-run restyle() after the tree, its classes/attributes, or the sheets change. */
#pragma once

#include "../../src/layout/dictionary.h"
#include "../../src/layout/layout.h"
#include "../../src/style/resources.h"
#include "../../src/style/style_engine.h"
#include "../../src/layout/scroll_source.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace veyra {

using css::ComputedStyle;
using css::ElementHandle;
using css::MatchDom;

class Engine {
public:
    explicit Engine(const MatchDom &dom);

    /* author CSS; returns false if the text could not be parsed at all (bad rules inside it
       are dropped, as in a browser). The engine keeps its own copy. */
    void add_stylesheet(std::string css);
    /* CSS from the user's or the browser's own defaults (below author rules) */
    void add_user_stylesheet(std::string css);
    void clear_stylesheets();

    /* what the sheets ask you to load. Fetch each import (relative to the sheet's url) and add it
       with add_stylesheet before the sheet that imported it; load fonts as your text system needs. */
    std::vector<css::FontFaceRule> font_faces() const;
    std::vector<css::ImportRule> imports() const;

    void set_viewport(double width, double height);
    void set_dark_mode(bool dark);
    void set_media(const css::MediaValues &media); /* everything else @media can ask */
    void set_reduced_motion(bool reduced);         /* prefers-reduced-motion */
    void set_default_font_size(double px);        /* what font-size: medium (the initial size) is; 16 by default */
    void set_user_agent_sheet(bool on);            /* the built-in browser defaults (on); off for a toolkit */

    /* Animations and transitions run on a clock you set, in milliseconds (any origin, steadily
       increasing). Set it, then restyle()/layout(); repeat while animating() is true. */
    void set_time(double ms) { engine_->set_time(ms); }
    bool animating() const { return engine_->animating(); }
    bool animating(ElementHandle element) const { return engine_->animating(element); }
    /* the animation and transition events of the restyles since the last call (dispatch them to your DOM) */
    std::vector<css::AnimationEvent> take_animation_events() { return engine_->take_animation_events(); }
    /* Scroll-driven animations (animation-timeline: scroll(), view(), named timelines) read scroll
       offsets from a source: css::LayoutScrollSource over the last layout, with scroll_to() for each
       scroller, or your own css::ScrollSource. Restyle after a scroll. Null turns them off. */
    void set_scroll_source(const css::ScrollSource *source) { engine_->set_scroll_source(source); }

    /* styles root and its descendants */
    void restyle(ElementHandle root);
    /* restyles one element and what is under it, keeping every other style as it was. Use it when
       only that element's classes, attributes or states changed (or its descendants'); a change
       that sibling selectors (+, ~, :nth-child) or :has() can see needs the parent restyled. */
    void restyle_subtree(ElementHandle element);

    /* Restyles and lays out the document. With @container rules this repeats (at most a few
       passes) until the containers' sizes stop changing; without them it is one pass. */
    std::unique_ptr<css::LayoutBox> layout(const css::LayoutHost &host, ElementHandle root, double viewport_width,
                                           double viewport_height = 0);
    /* Restyles and lays the document out for print (css::layout_pages): pages from the @page rules,
       the content fragmented into their areas. Set print media (StyleConfig) first if @media print matters. */
    css::PagedLayout layout_pages(const css::LayoutHost &host, ElementHandle root, const css::PageOptions &options = {});

    /* a computed property as CSS text ("" if the element has no style or the name is unknown) */
    std::string computed(ElementHandle element, std::string_view property) const;
    /* the element's computed style, or null */
    const ComputedStyle *style(ElementHandle element) const;
    /* the style of ::before, ::after, ::marker... when a rule styles it, else null */
    const ComputedStyle *pseudo_style(ElementHandle element, css::StyledPseudo pseudo) const;

    css::StyleEngine &engine() { return *engine_; }
    /* was the property declared for the element (or inherited from where it was)? see StyleEngine::declared */
    bool declared(ElementHandle element, std::string_view property) const;
    /* drops what the engine keeps for an element that is gone */
    void forget(ElementHandle element) { engine_->forget(element); }

private:
    void push();

    [[maybe_unused]] const MatchDom &dom_;   /* kept for the layout of the class (ABI) */
    css::StyleConfig config_;
    std::vector<std::unique_ptr<css::StyleSheet>> author_, user_;
    std::unique_ptr<css::StyleEngine> engine_;
};

} // namespace veyra

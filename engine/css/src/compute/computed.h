/* Computed values (css-cascade-5 7): the cascaded style of an element resolved against its
 * parent. var() is substituted and the value parsed again, CSS-wide keywords are resolved,
 * inherited properties are taken from the parent, and relative units become px (em, rem,
 * vw, absolute units, calc() where its parts allow) and colors become concrete.
 *
 * Left for layout: percentages, auto, and calc() that mixes percentages and lengths.
 * revert and revert-layer behave as unset (the UA sheet isn't tracked separately yet);
 * ex, ch, cap, ic and lh are approximated from the font size until a font is known. */
#pragma once

#include "../cascade/cascade.h"
#include "../cascade/registered.h"

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace veyra::css {

struct ComputeContext {
    double viewport_width = 1280, viewport_height = 800;
    bool dark = false; /* the used color scheme */
    double medium_font_px = 16;
    /* the query container's content box for container units (cqw...): width and height, or < 0 for none
       (the units then fall back to the viewport) */
    double container_w = -1, container_h = -1;
    bool *saw_container_units = nullptr; /* set when a value used them (layout must then settle the sizes) */
    const PropertyRegistry *registry = nullptr; /* @property registrations, if any matter */
    const FunctionRegistry *functions = nullptr; /* @function rules, if any */
};

/* A style holds a pointer per property: to its own value where the element declared or
   needed one, else to its parent's (inherited properties) or to the shared initial value.
   Styles keep their parent alive, so the pointers stay valid. */
class ComputedStyle {
public:
    ComputedStyle();
    const Value &get(PropertyId id) const { return *ptr_[static_cast<size_t>(id)]; }
    const std::map<std::string, std::string> &custom() const { return *custom_; }
    double font_px() const { return font_px_; }
    double root_font_px() const { return root_font_px_; }
    size_t own_count() const { return own_.size(); }
    /* A view of this style for laying a vertical writing mode out as horizontal text: width and height,
       their min/max, and the margins, paddings and border widths of the four sides are exchanged so that
       "top" is the block-start side and "left" the inline-start side; writing-mode reads horizontal-tb.
       `block_start_right` is true for vertical-rl (lines stack from the right), `inline_from_bottom` for
       sideways-lr (lines run up the page). The view borrows values
       from this style, which must outlive it. */
    ComputedStyle axis_swapped(bool block_start_right, bool inline_from_bottom = false) const;

private:
    friend std::shared_ptr<ComputedStyle> compute_style(const CascadedStyle &, std::shared_ptr<const ComputedStyle>,
                                                        const ComputeContext &, const WritingContext &);
    std::array<const Value *, kPropertyCount> ptr_;
    std::vector<Value> own_; /* reserved up front: ptr_ points into it */
    std::shared_ptr<const std::map<std::string, std::string>> custom_; /* shared with the parent when the element sets none */
    std::shared_ptr<const ComputedStyle> parent_;
    double font_px_ = 16, root_font_px_ = 16;
};

/* `parent` is the parent element's style (null for the root) */
std::shared_ptr<ComputedStyle> compute_style(const CascadedStyle &cascaded, std::shared_ptr<const ComputedStyle> parent,
                                             const ComputeContext &context, const WritingContext &writing = {});

/* the initial value of a property (Keyword/Invalid for ones with none yet) */
const Value &initial_value(PropertyId id);

} // namespace veyra::css

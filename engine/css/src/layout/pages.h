/* Paged media (css-page-3): @page rules, page selectors, the page context and its sixteen
 * margin boxes.
 *
 * Written from the specification (https://drafts.csswg.org/css-page-3/): page selectors and
 * their specificity (4.2), the cascade of page-context declarations (4.3), `size` (7.1), the
 * page margins (6.1) and the placement and sizing of the margin boxes (5.3). Pagination
 * itself is layout_pages() in layout.cc.
 *
 * @page rules in @layer cascade by layer, as style rules do. Not done: `marks`, `bleed` and
 * `page-orientation`. */
#pragma once

#include "../cascade/rule_set.h"
#include "../compute/computed.h"

#include <array>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace veyra::css {

/* the margin boxes, clockwise from the top-left corner */
enum class MarginBox : uint8_t {
    TopLeftCorner, TopLeft, TopCenter, TopRight, TopRightCorner,
    RightTop, RightMiddle, RightBottom,
    BottomRightCorner, BottomRight, BottomCenter, BottomLeft, BottomLeftCorner,
    LeftBottom, LeftMiddle, LeftTop,
    Count
};
constexpr size_t kMarginBoxCount = size_t(MarginBox::Count);
std::string_view margin_box_name(MarginBox b);
bool margin_box_from_name(std::string_view name, MarginBox &out); /* "top-left"...; ASCII case-insensitive */

/* one selector of an @page prelude: `name:first:left` */
struct PageSelector {
    std::string name;             /* empty: any page type */
    uint8_t first = 0, blank = 0, left = 0, right = 0; /* how many times each pseudo-class appears */
    /* (page type, :first and :blank, :left and :right), packed so that a larger number wins */
    uint32_t specificity() const { return (name.empty() ? 0u : 1u) << 16 | uint32_t(first + blank) << 8 | uint32_t(left + right); }
};

/* the prelude of an @page rule; an empty prelude is one selector matching every page. False when the
   prelude is invalid (the rule is then ignored). */
bool parse_page_selectors(const StyleSheet &sheet, Range prelude, std::vector<PageSelector> &out);

/* what the selectors can see of a page */
struct PageMatch {
    std::string_view name;  /* the used page name ("" when none applies) */
    bool first = false;     /* the document's first page */
    bool left = false;      /* a left page (else a right one) */
    bool blank = false;     /* a page left empty by a forced left/right break */
};
bool page_selector_matches(const PageSelector &s, const PageMatch &page);

/* the computed page context of one page */
struct PageContext {
    std::shared_ptr<const ComputedStyle> style;   /* the page box's style (it inherits from the root element) */
    std::array<std::shared_ptr<const ComputedStyle>, kMarginBoxCount> margin_boxes; /* null: no rule declared one */
    double width = 0, height = 0;                 /* the page box, px */
    double margin_top = 0, margin_right = 0, margin_bottom = 0, margin_left = 0; /* page margins, px */
    double area_width() const { return width - margin_left - margin_right; }
    double area_height() const { return height - margin_top - margin_bottom; }
};

/* the page box size `size` asks for (7.1); auto keeps the default, an orientation alone turns it */
void page_size(const Value &size, double default_w, double default_h, double &w, double &h);

/* The @page rules of a set of sheets, in cascade order. */
class PageRules {
public:
    void build(const std::vector<SheetInput> &sheets, const RuleConditions &conditions = {});
    bool empty() const { return rules_.empty(); }
    /* the page context for a page: the declarations of every matching rule, by origin and importance,
       then specificity, then order. `root` is the root element's style. */
    PageContext resolve(const PageMatch &page, const std::shared_ptr<const ComputedStyle> &root, const ComputeContext &context,
                        double default_w, double default_h) const;

private:
    struct Entry {
        std::vector<PageSelector> selectors;
        std::unique_ptr<DeclBlock> block;
        std::array<std::unique_ptr<DeclBlock>, kMarginBoxCount> margins;
        CascadeOrigin origin = CascadeOrigin::Author;
        uint32_t order = 0;
        uint16_t layer = 0xFFFF; /* cascade layer, by first appearance; 0xFFFF unlayered */
    };
    void add(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, CascadeOrigin origin,
             const RuleConditions &c, const std::string &prefix, uint16_t layer);
    uint16_t layer_index(const std::string &path, bool anonymous);
    std::vector<Entry> rules_;
    uint32_t next_ = 0;
    std::map<std::string, uint16_t> layer_ids_;
    uint16_t layers_ = 0;
};

/* Margin box sizing along one side of the page (5.3.2): the start, center and end box (for the top edge:
   top-left, top-center, top-right). `available` is the length between the corners. Out: each box's
   offset from the start of the side and its outer size; a box that is not generated gets size 0. */
struct MarginBoxExtent {
    bool generated = false;
    bool auto_size = true;
    double size = 0;                   /* the specified outer size, when not auto */
    double min_content = 0, max_content = 0; /* outer */
};
void place_margin_boxes(const MarginBoxExtent (&in)[3], double available, double (&offset)[3], double (&size)[3]);

} // namespace veyra::css

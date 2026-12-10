/* Paged media: written from css-page-3 (see pages.h). */
#include "pages.h"

#include "../cascade/cascade.h"
#include "../cascade/logical.h"
#include "layout.h"
#include "../values/consume.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace veyra::css {

namespace {

constexpr std::string_view kBoxNames[kMarginBoxCount] = {
    "top-left-corner", "top-left", "top-center", "top-right", "top-right-corner",
    "right-top", "right-middle", "right-bottom",
    "bottom-right-corner", "bottom-right", "bottom-center", "bottom-left", "bottom-left-corner",
    "left-bottom", "left-middle", "left-top",
};

/* css-page-3 5.3 (the UA defaults of each margin box): text-align and vertical-align */
constexpr const char *kBoxDefaults[kMarginBoxCount] = {
    "text-align:right;vertical-align:middle",  "text-align:left;vertical-align:middle",
    "text-align:center;vertical-align:middle", "text-align:right;vertical-align:middle",
    "text-align:left;vertical-align:middle",
    "text-align:center;vertical-align:top",    "text-align:center;vertical-align:middle",
    "text-align:center;vertical-align:bottom",
    "text-align:left;vertical-align:middle",   "text-align:right;vertical-align:middle",
    "text-align:center;vertical-align:middle", "text-align:left;vertical-align:middle",
    "text-align:right;vertical-align:middle",
    "text-align:center;vertical-align:bottom", "text-align:center;vertical-align:middle",
    "text-align:center;vertical-align:top",
};

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = char(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = char(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

const DeclBlock &box_defaults(MarginBox b)
{
    static std::array<std::unique_ptr<DeclBlock>, kMarginBoxCount> blocks;
    auto &p = blocks[size_t(b)];
    if (!p) p = parse_style_attribute(kBoxDefaults[size_t(b)]);
    return *p;
}

/* one block's place in the page cascade */
struct Ranked {
    const DeclBlock *block;
    CascadeOrigin origin;
    uint32_t specificity, order;
    uint16_t layer = 0xFFFF;
};

/* css-cascade-5 6.1 for page contexts: normal declarations by origin (UA, user, author), important
   ones in reverse; within an origin by specificity, then order */
void cascade_blocks(std::vector<Ranked> blocks, CascadedStyle &out)
{
    std::map<PropertyId, const Value *> won;
    std::map<std::string, std::string> custom;
    /* origin, then layer (unlayered strongest for normal declarations, weakest for important ones), then
       specificity, then order */
    auto key = [](const Ranked &r, bool important) {
        int o = int(r.origin);
        return std::tuple(important ? 2 - o : o, important ? 0xFFFF - r.layer : int(r.layer), r.specificity, r.order);
    };
    for (bool important : { false, true }) {
        std::stable_sort(blocks.begin(), blocks.end(),
                         [&](const Ranked &a, const Ranked &b) { return key(a, important) < key(b, important); });
        for (const Ranked &r : blocks) {
            for (const Longhand &l : important ? r.block->important : r.block->normal)
                won[logical_to_physical(l.id, WritingContext())] = &l.value;
            for (const CustomDecl &d : important ? r.block->custom_important : r.block->custom_normal)
                custom[d.name] = d.text;
        }
    }
    out.items.assign(won.begin(), won.end());
    out.custom = std::move(custom);
}

/* page margins: percentages of the page box's width (left, right) or height (top, bottom); auto is 0 */
double margin_px(const Value &v, double base)
{
    double px = 0;
    if (!resolve_length(v, base, px)) return 0;
    return px;
}

/* the spec's distribution of free space between two boxes (5.3.2.1), outer sizes in, used sizes out */
void distribute(double min_a, double max_a, double min_b, double max_b, double avail, double &a, double &b)
{
    double sum_max = max_a + max_b, sum_min = min_a + min_b;
    if (sum_max <= avail) {
        double extra = avail - sum_max;
        double fa = sum_max > 0 ? max_a / sum_max : 0.5;
        a = max_a + extra * fa;
        b = max_b + extra * (1 - fa);
    } else if (sum_min <= avail) {
        double span = sum_max - sum_min, extra = avail - sum_min;
        double fa = span > 0 ? (max_a - min_a) / span : 0.5;
        a = min_a + extra * fa;
        b = min_b + extra * (1 - fa);
    } else {
        double fa = sum_min > 0 ? min_a / sum_min : 0.5;
        a = avail * fa;
        b = avail * (1 - fa);
    }
}

/* the size descriptor (css-page-3 7.1): auto | <length [0,inf]>{1,2} | [ <page-size> || [ portrait | landscape ] ] */
bool parse_size_descriptor(const Token *tokens, size_t count, Value &out)
{
    Stream s(tokens, count);
    Context ctx;
    s.consume_ws();
    if (Maybe k = consume_ident_of(s, ValueId::Auto)) {
        s.consume_ws();
        if (!s.at_end()) return false;
        out = *k;
        return true;
    }
    std::vector<Value> items;
    for (int i = 0; i < 2; i++) {
        Maybe l = consume_length(s, ctx, ValueRange::NonNegative);
        if (!l) break;
        items.push_back(std::move(*l));
        s.consume_ws();
    }
    if (!items.empty()) {
        if (!s.at_end()) return false;
        out = items.size() == 1 ? items[0] : Value::list(ValueKind::List, std::move(items));
        return true;
    }
    auto page_name = [&] {
        return consume_ident_of(s, ValueId::A5, ValueId::A4, ValueId::A3, ValueId::B5, ValueId::B4, ValueId::JisB5,
                                ValueId::JisB4, ValueId::Letter, ValueId::Legal, ValueId::Ledger);
    };
    auto orientation = [&] { return consume_ident_of(s, ValueId::Portrait, ValueId::Landscape); };
    Maybe name = page_name();
    s.consume_ws();
    Maybe orient = orientation();
    s.consume_ws();
    if (!name && orient) { name = page_name(); s.consume_ws(); }
    if (!s.at_end() || (!name && !orient)) return false;
    if (name && orient) out = Value::list(ValueKind::List, { std::move(*name), std::move(*orient) });
    else out = name ? *name : *orient;
    return true;
}

} // namespace

std::string_view margin_box_name(MarginBox b) { return b < MarginBox::Count ? kBoxNames[size_t(b)] : std::string_view(); }

bool margin_box_from_name(std::string_view name, MarginBox &out)
{
    for (size_t i = 0; i < kMarginBoxCount; i++)
        if (iequals(name, kBoxNames[i])) { out = MarginBox(i); return true; }
    return false;
}

bool parse_page_selectors(const StyleSheet &sheet, Range prelude, std::vector<PageSelector> &out)
{
    out.clear();
    const Token *t = sheet.tokens(prelude);
    size_t n = prelude.end - prelude.begin, i = 0;
    auto skip_ws = [&] { while (i < n && (t[i].type == TokenType::Whitespace || t[i].type == TokenType::Comment)) i++; };
    skip_ws();
    if (i == n) { out.emplace_back(); return true; }
    for (;;) {
        PageSelector s;
        bool any = false;
        if (i < n && t[i].type == TokenType::Ident) { s.name = std::string(t[i].value); i++; any = true; }
        while (i < n && t[i].type == TokenType::Colon) {
            /* no white space inside a selector: `:first` follows directly */
            if (i + 1 >= n || t[i + 1].type != TokenType::Ident) return false;
            std::string_view p = t[i + 1].value;
            if (iequals(p, "first")) s.first++;
            else if (iequals(p, "blank")) s.blank++;
            else if (iequals(p, "left")) s.left++;
            else if (iequals(p, "right")) s.right++;
            else return false;
            i += 2;
            any = true;
        }
        if (!any) return false;
        out.push_back(std::move(s));
        skip_ws();
        if (i == n) return true;
        if (t[i].type != TokenType::Comma) return false;
        i++;
        skip_ws();
    }
}

bool page_selector_matches(const PageSelector &s, const PageMatch &page)
{
    if (!s.name.empty() && s.name != page.name) return false;
    if (s.first && !page.first) return false;
    if (s.blank && !page.blank) return false;
    if (s.left && !page.left) return false;
    if (s.right && page.left) return false;
    return true;
}

void page_size(const Value &size, double default_w, double default_h, double &w, double &h)
{
    w = default_w;
    h = default_h;
    constexpr double mm = 96 / 25.4, in = 96;
    auto named = [&](ValueId id, double &nw, double &nh) {
        switch (id) {
        case ValueId::A5: nw = 148 * mm; nh = 210 * mm; return true;
        case ValueId::A4: nw = 210 * mm; nh = 297 * mm; return true;
        case ValueId::A3: nw = 297 * mm; nh = 420 * mm; return true;
        case ValueId::B5: nw = 176 * mm; nh = 250 * mm; return true;
        case ValueId::B4: nw = 250 * mm; nh = 353 * mm; return true;
        case ValueId::JisB5: nw = 182 * mm; nh = 257 * mm; return true;
        case ValueId::JisB4: nw = 257 * mm; nh = 364 * mm; return true;
        case ValueId::Letter: nw = 8.5 * in; nh = 11 * in; return true;
        case ValueId::Legal: nw = 8.5 * in; nh = 14 * in; return true;
        case ValueId::Ledger: nw = 11 * in; nh = 17 * in; return true;
        default: return false;
        }
    };
    auto orient = [&](ValueId id) {
        bool wide = w > h;
        if ((id == ValueId::Landscape && !wide) || (id == ValueId::Portrait && wide)) std::swap(w, h);
    };
    if (size.kind == ValueKind::Keyword) {
        if (size.id == ValueId::Landscape || size.id == ValueId::Portrait) orient(size.id);
        else named(size.id, w, h);
        return;
    }
    double a = 0, b = 0;
    if (size.kind != ValueKind::List) { /* one length: a square */
        if (resolve_length(size, 0, a)) w = h = a;
        return;
    }
    if (size.items.empty()) return;
    if (resolve_length(size.items[0], 0, a)) {
        if (size.items.size() < 2 || !resolve_length(size.items[1], 0, b)) b = a;
        w = a;
        h = b;
        return;
    }
    for (const Value &v : size.items) /* a page size, then an orientation */
        if (v.kind == ValueKind::Keyword) {
            if (v.id == ValueId::Landscape || v.id == ValueId::Portrait) orient(v.id);
            else named(v.id, w, h);
        }
}

uint16_t PageRules::layer_index(const std::string &path, bool anonymous)
{
    if (!anonymous)
        if (auto it = layer_ids_.find(path); it != layer_ids_.end()) return it->second;
    uint16_t id = layers_++;
    if (!anonymous) layer_ids_[path] = id;
    return id;
}

void PageRules::add(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, CascadeOrigin origin,
                    const RuleConditions &c, const std::string &prefix, uint16_t layer)
{
    auto dotted = [&](const std::vector<std::string_view> &parts) {
        std::string name = prefix;
        for (std::string_view part : parts) {
            if (!name.empty()) name += '.';
            name += part;
        }
        return name;
    };
    for (const std::unique_ptr<Rule> &rp : rules) {
        const Rule &r = *rp;
        switch (r.type) {
        case RuleType::Media: case RuleType::Supports:
            if (!c.applies || c.applies(sheet, r)) add(sheet, r.children, origin, c, prefix, layer);
            break;
        case RuleType::LayerStatement:
            for (const auto &path : r.layers) layer_index(dotted(path), false);
            break;
        case RuleType::LayerBlock: {
            bool anon = r.layers.empty() || r.layers[0].empty();
            std::string full = anon ? prefix + "<anon" + std::to_string(layers_) + ">" : dotted(r.layers[0]);
            add(sheet, r.children, origin, c, full, layer_index(full, anon));
            break;
        }
        case RuleType::Page: {
            Entry e;
            if (!parse_page_selectors(sheet, r.prelude, e.selectors)) break;
            e.block = make_block(sheet, r.declarations);
            for (const Declaration &d : r.declarations) { /* the size descriptor, which make_block leaves out */
                Longhand l;
                if (d.id != PropertyId::Invalid || !iequals(d.name, "size") ||
                    !parse_size_descriptor(sheet.tokens(d.value), d.value.end - d.value.begin, l.value))
                    continue;
                l.id = PropertyId::Size;
                (d.important ? e.block->important : e.block->normal).push_back(std::move(l));
            }
            for (const std::unique_ptr<Rule> &m : r.children) {
                MarginBox mb;
                if (m->type != RuleType::PageMargin || !margin_box_from_name(m->name, mb)) continue;
                auto block = make_block(sheet, m->declarations);
                auto &slot = e.margins[size_t(mb)];
                if (!slot) { slot = std::move(block); continue; }
                /* the same box twice in one rule: the later declarations win */
                for (Longhand &l : block->normal) slot->normal.push_back(std::move(l));
                for (Longhand &l : block->important) slot->important.push_back(std::move(l));
                for (CustomDecl &d : block->custom_normal) slot->custom_normal.push_back(std::move(d));
                for (CustomDecl &d : block->custom_important) slot->custom_important.push_back(std::move(d));
            }
            e.origin = origin;
            e.order = next_++;
            e.layer = layer;
            rules_.push_back(std::move(e));
            break;
        }
        default: break;
        }
    }
}

void PageRules::build(const std::vector<SheetInput> &sheets, const RuleConditions &conditions)
{
    rules_.clear();
    next_ = 0;
    layer_ids_.clear();
    layers_ = 0;
    for (const SheetInput &s : sheets)
        if (s.sheet) add(*s.sheet, s.sheet->rules, s.origin, conditions, "", 0xFFFF);
}

PageContext PageRules::resolve(const PageMatch &page, const std::shared_ptr<const ComputedStyle> &root,
                               const ComputeContext &context, double default_w, double default_h) const
{
    PageContext out;
    std::vector<Ranked> blocks;
    std::array<std::vector<Ranked>, kMarginBoxCount> boxes;
    for (const Entry &e : rules_) {
        /* the most specific of the rule's selectors that matches */
        bool hit = false;
        uint32_t spec = 0;
        for (const PageSelector &s : e.selectors)
            if (page_selector_matches(s, page)) { spec = hit ? std::max(spec, s.specificity()) : s.specificity(); hit = true; }
        if (!hit) continue;
        blocks.push_back({ e.block.get(), e.origin, spec, e.order, e.layer });
        for (size_t i = 0; i < kMarginBoxCount; i++)
            if (e.margins[i]) boxes[i].push_back({ e.margins[i].get(), e.origin, spec, e.order, e.layer });
    }
    CascadedStyle c;
    cascade_blocks(blocks, c);
    out.style = compute_style(c, root, context);
    const ComputedStyle &s = *out.style;
    page_size(s.get(PropertyId::Size), default_w, default_h, out.width, out.height);
    out.margin_top = margin_px(s.get(PropertyId::MarginTop), out.height);
    out.margin_bottom = margin_px(s.get(PropertyId::MarginBottom), out.height);
    out.margin_left = margin_px(s.get(PropertyId::MarginLeft), out.width);
    out.margin_right = margin_px(s.get(PropertyId::MarginRight), out.width);
    for (size_t i = 0; i < kMarginBoxCount; i++) {
        if (boxes[i].empty()) continue;
        boxes[i].push_back({ &box_defaults(MarginBox(i)), CascadeOrigin::UserAgent, 0, 0 });
        CascadedStyle mc;
        cascade_blocks(boxes[i], mc);
        out.margin_boxes[i] = compute_style(mc, out.style, context);
    }
    return out;
}

void place_margin_boxes(const MarginBoxExtent (&in)[3], double available, double (&offset)[3], double (&size)[3])
{
    const MarginBoxExtent &a = in[0], &b = in[1], &c = in[2];
    for (int i = 0; i < 3; i++) size[i] = in[i].generated ? (in[i].auto_size ? 0 : in[i].size) : 0;
    auto mins = [](const MarginBoxExtent &e) { return e.generated ? e.min_content : 0.0; };
    auto maxs = [](const MarginBoxExtent &e) { return e.generated ? e.max_content : 0.0; };
    if (!b.generated) {
        /* the start and end boxes share the side (5.3.2.2) */
        if (a.generated && c.generated && !a.auto_size && c.auto_size) size[2] = available - size[0];
        else if (a.generated && c.generated && a.auto_size && !c.auto_size) size[0] = available - size[2];
        else if (a.auto_size && c.auto_size) {
            double sa, sc;
            distribute(mins(a), maxs(a), mins(c), maxs(c), available, sa, sc);
            if (a.generated) size[0] = sa;
            if (c.generated) size[2] = sc;
        } else if (a.generated && a.auto_size) size[0] = available;
        else if (c.generated && c.auto_size) size[2] = available;
    } else {
        /* the center box is centered: size it against an imaginary box twice the larger side box */
        if (b.auto_size) {
            double ac_min = 2 * std::max(mins(a), mins(c)), ac_max = 2 * std::max(maxs(a), maxs(c));
            double sb, sac;
            distribute(b.min_content, b.max_content, ac_min, ac_max, available, sb, sac);
            size[1] = sb;
        }
        double side = std::max(0.0, (available - size[1]) / 2);
        if (a.generated && a.auto_size) size[0] = side;
        if (c.generated && c.auto_size) size[2] = side;
    }
    for (double &s : size) s = std::max(0.0, s);
    offset[0] = 0;
    offset[1] = (available - size[1]) / 2;
    offset[2] = available - size[2];
}

} // namespace veyra::css

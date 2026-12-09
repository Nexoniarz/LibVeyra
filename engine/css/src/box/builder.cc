/* Building the box tree: see box_tree.h and docs/box-tree.md (Step 3).
 *
 * The insertion rules (which box an element's box goes into, anonymous
 * block wrappers keeping a block container's children all block-level or
 * all inline-level) follow Ladybird's TreeBuilder
 * (Libraries/LibWeb/Layout/TreeBuilder.cpp at 41ebdb39125d, its
 * insertion_parent_for_inline_node and insertion_parent_for_block_node;
 * Copyright (c) 2018-present, the Ladybird developers; BSD-2-Clause:
 * engine/css/LICENSE.ladybird), with one change for LayoutNG: an in-flow
 * block-level box inside an inline box stays there, wrapped in an anonymous
 * block marked block-in-inline (LayoutNG's InlineItem::kBlockInInline),
 * where Ladybird puts the block in the inline as it is.
 *
 * What gets which box is ours, from css-display-3 (2, and appendix B for
 * display: contents on replaced elements), CSS 2 9.2 and the HTML spec's
 * rendering section. White space: an anonymous wrapper of collapsible white
 * space only (between blocks, or between flex and grid items) is dropped
 * (CSS 2 9.2.2.1, css-text-3 4.1.1, css-flexbox-1 4). */
#include "box_tree.h"

#include <cstring>

namespace aperture::css {

/* --- Box --------------------------------------------------------------- */

void Box::append(Box *child) { insert_before(child, nullptr); }

void Box::insert_before(Box *child, Box *before)
{
    child->parent = this;
    child->next = before;
    child->prev = before ? before->prev : last_child;
    if (child->prev)
        child->prev->next = child;
    else
        first_child = child;
    if (before)
        before->prev = child;
    else
        last_child = child;
}

void Box::remove(Box *child)
{
    if (child->prev)
        child->prev->next = child->next;
    else
        first_child = child->next;
    if (child->next)
        child->next->prev = child->prev;
    else
        last_child = child->prev;
    child->parent = child->prev = child->next = nullptr;
}

const char *box_kind_name(BoxKind k)
{
    switch (k) {
    case BoxKind::View: return "View";
    case BoxKind::BlockFlow: return "BlockFlow";
    case BoxKind::Inline: return "Inline";
    case BoxKind::Text: return "Text";
    case BoxKind::LineBreak: return "LineBreak";
    case BoxKind::FlexibleBox: return "FlexibleBox";
    case BoxKind::Grid: return "Grid";
    case BoxKind::Table: return "Table";
    case BoxKind::TableCaption: return "TableCaption";
    case BoxKind::TableSection: return "TableSection";
    case BoxKind::TableRow: return "TableRow";
    case BoxKind::TableColumn: return "TableColumn";
    case BoxKind::TableCell: return "TableCell";
    case BoxKind::Replaced: return "Replaced";
    case BoxKind::FormControl: return "FormControl";
    case BoxKind::Ruby: return "Ruby";
    }
    return "?";
}

DisplayType display_type(const Value &display)
{
    using V = ValueId;
    using O = DisplayType::Outer;
    using I = DisplayType::Inner;
    using N = DisplayType::Internal;
    DisplayType d;
    auto apply = [&](ValueId id) {
        switch (id) {
        case V::None: d.outer = O::None; break;
        case V::Contents: d.outer = O::Contents; break;
        case V::Block: d.outer = O::Block; break;
        case V::Inline: d.outer = O::Inline; break;
        case V::RunIn: d.outer = O::RunIn; break;
        case V::Flow: d.inner = I::Flow; break;
        case V::FlowRoot: d.inner = I::FlowRoot; break;
        case V::Table: d.inner = I::Table; break;
        case V::Flex: d.inner = I::Flex; break;
        case V::Grid:
        case V::GridLanes: d.inner = I::Grid; break;
        case V::Ruby: d.inner = I::Ruby; break;
        case V::Math: d.inner = I::Math; break;
        case V::ListItem: d.list_item = true; break;
        default: break;
        }
    };
    if (display.kind == ValueKind::List) {
        d.outer = O::Block; /* an inner keyword alone means block-level */
        bool outer_given = false;
        for (const Value &k : display.items) {
            if (k.is(V::Block) || k.is(V::Inline) || k.is(V::RunIn))
                outer_given = true;
            apply(k.id);
        }
        if (!outer_given && d.inner == I::Ruby)
            d.outer = O::Inline;
        return d;
    }
    switch (display.id) {
    case V::None: d.outer = O::None; break;
    case V::Contents: d.outer = O::Contents; break;
    case V::Block: d.outer = O::Block; break;
    case V::Inline: break;
    case V::RunIn: d.outer = O::RunIn; break;
    case V::FlowRoot: d.outer = O::Block, d.inner = I::FlowRoot; break;
    case V::Flow: d.outer = O::Block; break;
    case V::ListItem: d.outer = O::Block, d.list_item = true; break;
    case V::InlineBlock: d.inner = I::FlowRoot; break;
    case V::Table: d.outer = O::Block, d.inner = I::Table; break;
    case V::InlineTable: d.inner = I::Table; break;
    case V::Flex: d.outer = O::Block, d.inner = I::Flex; break;
    case V::InlineFlex:
    case V::WebkitInlineFlex: d.inner = I::Flex; break;
    case V::Grid:
    case V::GridLanes: d.outer = O::Block, d.inner = I::Grid; break;
    case V::InlineGrid:
    case V::InlineGridLanes: d.inner = I::Grid; break;
    case V::WebkitBox: d.outer = O::Block, d.inner = I::Flex, d.legacy_box = true; break;
    case V::WebkitInlineBox: d.inner = I::Flex, d.legacy_box = true; break;
    case V::WebkitFlex: d.outer = O::Block, d.inner = I::Flex; break;
    case V::Ruby: d.inner = I::Ruby; break;
    case V::Math: d.inner = I::Math; break;
    case V::TableRowGroup: d.outer = O::Internal, d.internal = N::RowGroup; break;
    case V::TableHeaderGroup: d.outer = O::Internal, d.internal = N::HeaderGroup; break;
    case V::TableFooterGroup: d.outer = O::Internal, d.internal = N::FooterGroup; break;
    case V::TableRow: d.outer = O::Internal, d.internal = N::Row; break;
    case V::TableCell: d.outer = O::Internal, d.internal = N::Cell; break;
    case V::TableColumnGroup: d.outer = O::Internal, d.internal = N::ColumnGroup; break;
    case V::TableColumn: d.outer = O::Internal, d.internal = N::Column; break;
    case V::TableCaption: d.outer = O::Internal, d.internal = N::Caption; break;
    case V::RubyBase: d.outer = O::Internal, d.internal = N::RubyBase; break;
    case V::RubyText: d.outer = O::Internal, d.internal = N::RubyText; break;
    default: break;
    }
    return d;
}

/* --- BoxTree ----------------------------------------------------------- */

Box *BoxTree::make(BoxKind kind, uint32_t flags, const ap_node *node, std::shared_ptr<const ComputedStyle> style)
{
    Box &b = boxes_.emplace_back();
    b.kind = kind;
    b.flags = flags;
    b.node = node;
    b.style = std::move(style);
    if (node && !by_node_.count(node))
        by_node_[node] = &b;
    return &b;
}

Box *BoxTree::box_of(const ap_node *n) const
{
    auto it = by_node_.find(n);
    return it == by_node_.end() ? nullptr : it->second;
}

namespace {

bool tag_is(const ap_node *el, std::initializer_list<const char *> tags)
{
    if (!el || !el->name)
        return false;
    for (const char *t : tags)
        if (std::strcmp(el->name, t) == 0)
            return true;
    return false;
}

bool ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? char(*a + 32) : *a, y = *b >= 'A' && *b <= 'Z' ? char(*b + 32) : *b;
        if (x != y)
            return false;
    }
    return *a == *b;
}

/* elements whose content is outside CSS's model: replaced (HTML 15.4) */
bool replaced_element(const ap_node *el)
{
    if (tag_is(el, { "img", "video", "canvas", "iframe", "embed", "audio" }))
        return true;
    if (tag_is(el, { "object" }))
        return ap_node_attr(el, "data") != nullptr; /* else its fallback content renders */
    if (tag_is(el, { "svg" })) /* an <svg> in HTML: the host draws it */
        return !el->parent || !el->parent->name || std::strcmp(el->parent->name, "svg") != 0;
    if (tag_is(el, { "input" })) {
        const char *type = ap_node_attr(el, "type");
        return type && ieq(type, "image");
    }
    return false;
}

/* form controls whose inside isn't the element's children (Step 6 builds it) */
bool form_control(const ap_node *el)
{
    return tag_is(el, { "input", "select", "textarea", "meter", "progress" }) && !replaced_element(el);
}

/* css-display-3 appendix B: display: contents is none on these */
bool contents_is_none(const ap_node *el)
{
    return replaced_element(el) || form_control(el) ||
           tag_is(el, { "br", "wbr", "canvas", "embed", "object", "audio", "iframe", "img", "video", "frame",
                        "frameset", "input", "textarea", "select", "legend", "button", "details", "fieldset" }) ||
           (tag_is(el, { "svg" }) && el->parent && tag_is(el->parent, { "svg" }) == false && false);
}

bool collapsible_white_space(const Box &text)
{
    const Value &collapse = text.style->get(PropertyId::WhiteSpaceCollapse);
    if (!collapse.is(ValueId::Collapse))
        return false;
    for (char c : text.text)
        if (!(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'))
            return false;
    return true;
}

} // namespace

class BoxBuilder {
  public:
    BoxBuilder(BoxTree &tree, const StyleEngine &engine, const ComputeContext &ctx)
        : tree_(tree), engine_(engine), ctx_(ctx)
    {
    }

    void build(const ap_doc *doc)
    {
        const ComputedStyle *root = engine_.root_style();
        std::shared_ptr<const ComputedStyle> view_style =
            anonymous_style(nullptr, Value::keyword(ValueId::Block), ctx_);
        tree_.view_ = tree_.make(BoxKind::View, Box::kAnonymous, nullptr, view_style);
        (void)root;
        for (const ap_node *n = doc->root->first; n; n = n->next)
            if (n->type == AP_NODE_ELEMENT)
                node(n, tree_.view_, nullptr);
        finish(tree_.view_);
    }

  private:
    /* a DOM node's boxes into parent. contents_style: the style text takes
       when its parent element is display: contents */
    void node(const ap_node *n, Box *parent, const ComputedStyle *)
    {
        if (n->type == AP_NODE_TEXT) {
            if (!n->text || !*n->text)
                return;
            const ap_node *styled = n->parent;
            const ElementStyle *es = styled ? engine_.get(styled) : nullptr;
            if (!es)
                return;
            Box *t = tree_.make(BoxKind::Text, Box::kInline, n, es->style);
            t->text = n->text;
            insert(parent, t);
            return;
        }
        if (n->type != AP_NODE_ELEMENT)
            return;
        const ElementStyle *es = engine_.get(n);
        if (!es)
            return;
        DisplayType d = display_type(es->style->get(PropertyId::Display));
        if (d.outer == DisplayType::Outer::Contents && contents_is_none(n))
            d.outer = DisplayType::Outer::None;
        if (d.outer == DisplayType::Outer::None)
            return;
        if (d.outer == DisplayType::Outer::Contents) {
            /* no box: its ::before, children and ::after go to parent */
            pseudo(n, *es, StyledPseudo::Before, parent);
            for (const ap_node *k = n->first; k; k = k->next)
                node(k, parent, es->style.get());
            pseudo(n, *es, StyledPseudo::After, parent);
            return;
        }
        Box *box = element_box(n, es->style, d);
        insert(parent, box);
        if (box->kind == BoxKind::Replaced || box->kind == BoxKind::FormControl || box->kind == BoxKind::LineBreak)
            return; /* their insides aren't their children (Step 6) */
        pseudo(n, *es, StyledPseudo::Before, box);
        for (const ap_node *k = n->first; k; k = k->next)
            node(k, box, nullptr);
        pseudo(n, *es, StyledPseudo::After, box);
    }

    /* the box an element's display (and what it is) makes */
    Box *element_box(const ap_node *n, const std::shared_ptr<const ComputedStyle> &style, const DisplayType &d)
    {
        using O = DisplayType::Outer;
        using I = DisplayType::Inner;
        using N = DisplayType::Internal;
        uint32_t flags = 0;
        bool inline_level = d.outer == O::Inline;
        if (inline_level)
            flags |= Box::kInline;
        const Value &position = style->get(PropertyId::Position);
        if (position.is(ValueId::Absolute) || position.is(ValueId::Fixed))
            flags |= Box::kOutOfFlow;
        else if (!style->get(PropertyId::Float).is(ValueId::None))
            flags |= Box::kFloating;
        if (d.list_item)
            flags |= Box::kListItem;
        BoxKind kind;
        if (tag_is(n, { "br" })) {
            kind = BoxKind::LineBreak;
            flags |= Box::kInline;
            flags &= ~Box::kAtomicInline;
        } else if (replaced_element(n) || form_control(n)) {
            kind = replaced_element(n) ? BoxKind::Replaced : BoxKind::FormControl;
            if (inline_level || d.outer == O::Internal) /* table parts: replaced ones stay inline (css-tables-3) */
                flags |= Box::kInline | Box::kAtomicInline;
        } else if (d.outer == O::Internal) {
            switch (d.internal) {
            case N::RowGroup:
            case N::HeaderGroup:
            case N::FooterGroup: kind = BoxKind::TableSection; break;
            case N::Row: kind = BoxKind::TableRow; break;
            case N::Cell: kind = BoxKind::TableCell; break;
            case N::ColumnGroup:
            case N::Column: kind = BoxKind::TableColumn; break;
            case N::Caption: kind = BoxKind::TableCaption; break;
            default: kind = BoxKind::Inline, flags |= Box::kInline; break; /* ruby-base, ruby-text */
            }
        } else {
            switch (d.inner) {
            case I::Table: kind = BoxKind::Table; break;
            case I::Flex: kind = BoxKind::FlexibleBox; break;
            case I::Grid: kind = BoxKind::Grid; break;
            case I::FlowRoot: kind = BoxKind::BlockFlow; break;
            case I::Ruby: kind = inline_level ? BoxKind::Ruby : BoxKind::BlockFlow; break;
            default: kind = inline_level ? BoxKind::Inline : BoxKind::BlockFlow; break; /* flow, math */
            }
            /* inline-level boxes that aren't inline boxes are atomic */
            if (inline_level && kind != BoxKind::Inline && kind != BoxKind::Ruby)
                flags |= Box::kAtomicInline;
            /* a button's content is in a block of its own (Ladybird's button wrapper: Step 6) */
            if (tag_is(n, { "button" }) && kind == BoxKind::Inline) {
                kind = BoxKind::BlockFlow;
                flags |= Box::kAtomicInline;
            }
        }
        return tree_.make(kind, flags, n, style);
    }

    /* ::before or ::after: a box when content makes one (strings for now;
       counters, quotes, attr() and images are Step 5) */
    void pseudo(const ap_node *n, const ElementStyle &es, StyledPseudo which, Box *parent)
    {
        const ComputedStyle *ps = es.pseudo_style(which);
        if (!ps)
            return;
        const Value &content = ps->get(PropertyId::Content);
        if (content.kind != ValueKind::SlashList || content.items.empty())
            return; /* none, normal */
        std::shared_ptr<const ComputedStyle> style = es.pseudo[size_t(which)];
        DisplayType d = display_type(style->get(PropertyId::Display));
        if (d.outer == DisplayType::Outer::None)
            return;
        Box *box = element_box(nullptr, style, d);
        box->flags |= Box::kGenerated;
        box->pseudo = pseudo_element(which);
        box->node = nullptr;
        (void)n;
        insert(parent, box);
        for (const Value &part : content.items[0].items) {
            if (part.kind != ValueKind::String || part.text.empty())
                continue;
            Box *t = tree_.make(BoxKind::Text, Box::kInline | Box::kGenerated, nullptr, style);
            t->text = part.text;
            insert(box, t);
        }
    }

    /* --- insertion (Ladybird's insert_node_into_inline_or_block_ancestor) --- */

    static bool flex_or_grid(const Box *b) { return b->kind == BoxKind::FlexibleBox || b->kind == BoxKind::Grid; }
    static bool table_part(const Box *b)
    {
        return b->kind == BoxKind::Table || b->kind == BoxKind::TableSection || b->kind == BoxKind::TableRow ||
               b->kind == BoxKind::TableColumn;
    }

    static bool has_in_flow_block_children(const Box *b)
    {
        for (const Box *c = b->first_child; c; c = c->next)
            if (!c->IsInline() && c->IsInFlow())
                return true;
        return false;
    }
    static bool has_inline_or_in_flow_children(const Box *b)
    {
        for (const Box *c = b->first_child; c; c = c->next)
            if (c->IsInline() || c->IsInFlow())
                return true;
        return false;
    }

    Box *anonymous_block(Box *parent)
    {
        Box *a = tree_.make(BoxKind::BlockFlow, Box::kAnonymous | Box::kChildrenInline, nullptr,
                            anonymous_style(parent->style, Value::keyword(ValueId::Block), ctx_));
        return a;
    }

    /* the last child if it's an anonymous block of inline content, else a new one */
    Box *trailing_inline_wrapper(Box *parent)
    {
        Box *last = parent->last_child;
        if (!last || !last->IsAnonymous() || last->kind != BoxKind::BlockFlow || !last->ChildrenInline() ||
            last->IsBlockInInline() || (last->flags & Box::kGenerated)) {
            last = anonymous_block(parent);
            parent->append(last);
        }
        return last;
    }

    void insert(Box *parent, Box *child)
    {
        if (child->IsInline())
            insert_inline(parent, child);
        else
            insert_block(parent, child);
    }

    void insert_inline(Box *parent, Box *child)
    {
        Box *at = parent;
        if (parent->IsLayoutInline() || table_part(parent))
            at = parent; /* (table fix-up wraps it later: Step 4) */
        else if (flex_or_grid(parent))
            at = trailing_inline_wrapper(parent);
        else if (has_in_flow_block_children(parent) && !parent->ChildrenInline())
            at = trailing_inline_wrapper(parent);
        at->append(child);
        at->flags |= Box::kChildrenInline;
    }

    void insert_block(Box *parent, Box *child)
    {
        /* in an inline box: out-of-flow ones as they are, in-flow ones in a
           block-in-inline wrapper (LayoutNG) */
        if (parent->IsLayoutInline()) {
            if (child->IsInFlow()) {
                Box *wrapper = tree_.make(BoxKind::BlockFlow, Box::kAnonymous | Box::kBlockInInline | Box::kInline,
                                          nullptr, anonymous_style(parent->style, Value::keyword(ValueId::Block), ctx_));
                parent->append(wrapper);
                wrapper->append(child);
            } else {
                parent->append(child);
            }
            return;
        }
        if (flex_or_grid(parent) || table_part(parent) || !has_inline_or_in_flow_children(parent)) {
            parent->append(child);
            if (child->IsInFlow() && !flex_or_grid(parent) && !table_part(parent))
                parent->flags &= ~Box::kChildrenInline;
            return;
        }
        if (!child->IsInFlow()) {
            /* floats and positioned boxes join a trailing run of inline content */
            Box *last = parent->last_child;
            if (!parent->ChildrenInline() && last && last->IsAnonymous() && last->ChildrenInline() &&
                !last->IsBlockInInline() && !(last->flags & Box::kGenerated))
                last->append(child);
            else
                parent->append(child);
            return;
        }
        if (parent->ChildrenInline()) {
            /* inline siblings so far go into an anonymous block */
            Box *wrapper = anonymous_block(parent);
            while (Box *c = parent->first_child) {
                parent->remove(c);
                wrapper->append(c);
            }
            parent->append(wrapper);
            parent->flags &= ~Box::kChildrenInline;
        }
        parent->append(child);
    }

    /* --- after building -------------------------------------------------- */

    static bool white_space_only(const Box *b)
    {
        for (const Box *c = b->first_child; c; c = c->next) {
            if (c->kind == BoxKind::Text) {
                if (!collapsible_white_space(*c))
                    return false;
            } else {
                return false;
            }
        }
        return true;
    }

    void finish(Box *b)
    {
        bool blocks = !b->IsLayoutInline() && (has_in_flow_block_children(b) || flex_or_grid(b));
        for (Box *c = b->first_child; c;) {
            Box *next = c->next;
            /* an anonymous wrapper of white space between blocks or items renders nothing */
            if (blocks && c->IsAnonymous() && c->kind == BoxKind::BlockFlow && !c->IsBlockInInline() &&
                c->ChildrenInline() && white_space_only(c))
                b->remove(c);
            else
                finish(c);
            c = next;
        }
        /* an empty block container lays out as inline content (LayoutNG's ChildrenInline()) */
        if (b->IsBlockContainer() && !has_in_flow_block_children(b))
            b->flags |= Box::kChildrenInline;
        if (b->IsBlockContainer() && has_in_flow_block_children(b))
            b->flags &= ~Box::kChildrenInline;
    }

    BoxTree &tree_;
    const StyleEngine &engine_;
    const ComputeContext &ctx_;
};

void BoxTree::build(const ap_doc *doc, const StyleEngine &engine, const ComputeContext &ctx)
{
    boxes_.clear();
    by_node_.clear();
    view_ = nullptr;
    if (!doc || !doc->root)
        return;
    BoxBuilder(*this, engine, ctx).build(doc);
}

} // namespace aperture::css

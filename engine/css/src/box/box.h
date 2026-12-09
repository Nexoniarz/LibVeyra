/* The box tree (docs/box-tree.md): what layout lays out. A Box per element
 * box, text run, generated box and anonymous box; parent, first and last
 * child, siblings.
 *
 * Ours (Blink's LayoutObject and its subclasses are LGPL). The accessors
 * are named after the part of LayoutObject that LayoutNG's BSD files
 * (block_node.cc, inline_node.cc, inline_items_builder.cc) call, so that
 * Stage 4's ports read naturally: IsInline(), ChildrenInline(),
 * IsFloating(), IsOutOfFlowPositioned(), IsAtomicInlineLevel()... */
#pragma once

#include "../compute/computed.h"
#include "../selectors/selector.h"

#include <aperture/doc/doc.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace aperture::css {

/* after the LayoutNG classes each kind will be laid out by */
enum class BoxKind : uint8_t {
    View,         /* the initial containing block: the root element's parent */
    BlockFlow,    /* a block container: block, flow-root, inline-block, list-item, anonymous blocks */
    Inline,       /* an inline box */
    Text,         /* a run of text (a text node, or generated text) */
    LineBreak,    /* <br> */
    FlexibleBox,  /* flex, inline-flex, -webkit-box */
    Grid,         /* grid, inline-grid, grid-lanes */
    Table,
    TableCaption,
    TableSection, /* table-row-group, -header-group, -footer-group */
    TableRow,
    TableColumn,  /* table-column, table-column-group */
    TableCell,
    Replaced,     /* img, video, canvas, iframe, embed, object, svg */
    FormControl,  /* input, select, textarea (their inside: Step 6) */
    Ruby,         /* ruby, laid out as an inline box for now */
};
const char *box_kind_name(BoxKind k);

/* a computed display value, taken apart (css-display-3 2) */
struct DisplayType {
    enum class Outer : uint8_t { None, Contents, Block, Inline, RunIn, Internal };
    enum class Inner : uint8_t { Flow, FlowRoot, Table, Flex, Grid, Ruby, Math };
    /* for Outer::Internal: which table or ruby part */
    enum class Internal : uint8_t {
        None, RowGroup, HeaderGroup, FooterGroup, Row, Cell, ColumnGroup, Column, Caption, RubyBase, RubyText
    };
    Outer outer = Outer::Inline;
    Inner inner = Inner::Flow;
    Internal internal = Internal::None;
    bool list_item = false;
    bool legacy_box = false; /* -webkit-box: a flex container */
};
DisplayType display_type(const Value &display);

class Box {
  public:
    enum Flag : uint32_t {
        kInline = 1 << 0,         /* inline-level */
        kAtomicInline = 1 << 1,   /* an inline-level box laid out as one piece (inline-block, img...) */
        kChildrenInline = 1 << 2, /* its in-flow children are inline-level */
        kAnonymous = 1 << 3,
        kBlockInInline = 1 << 4,  /* the anonymous block around a block-level box inside an inline */
        kFloating = 1 << 5,
        kOutOfFlow = 1 << 6,      /* absolutely or fixed positioned */
        kListItem = 1 << 7,
        kGenerated = 1 << 8,      /* made by a pseudo-element */
    };

    BoxKind kind = BoxKind::BlockFlow;
    uint32_t flags = 0;
    Box *parent = nullptr, *first_child = nullptr, *last_child = nullptr, *prev = nullptr, *next = nullptr;
    const ap_node *node = nullptr;       /* nullptr: anonymous, or generated content */
    std::optional<PseudoElement> pseudo; /* the pseudo-element it's for (::before...), if any */
    std::shared_ptr<const ComputedStyle> style;
    std::string text; /* Text: its characters, as in the DOM (inline layout collapses white space) */

    /* LayoutObject's names */
    const ComputedStyle &Style() const { return *style; }
    Box *Parent() const { return parent; }
    Box *FirstChild() const { return first_child; }
    Box *LastChild() const { return last_child; }
    Box *NextSibling() const { return next; }
    Box *PreviousSibling() const { return prev; }
    const ap_node *GetNode() const { return node; }
    bool IsText() const { return kind == BoxKind::Text; }
    bool IsBR() const { return kind == BoxKind::LineBreak; }
    bool IsInline() const { return flags & kInline; }
    bool IsAtomicInlineLevel() const { return flags & kAtomicInline; }
    bool ChildrenInline() const { return flags & kChildrenInline; }
    bool IsAnonymous() const { return flags & kAnonymous; }
    bool IsBlockInInline() const { return flags & kBlockInInline; }
    bool IsFloating() const { return flags & kFloating; }
    bool IsOutOfFlowPositioned() const { return flags & kOutOfFlow; }
    bool IsFloatingOrOutOfFlowPositioned() const { return flags & (kFloating | kOutOfFlow); }
    bool IsListItem() const { return flags & kListItem; }
    bool IsLayoutInline() const { return kind == BoxKind::Inline || kind == BoxKind::Ruby; }
    bool IsLayoutBlockFlow() const { return kind == BoxKind::BlockFlow || kind == BoxKind::View; }
    bool IsFlexibleBox() const { return kind == BoxKind::FlexibleBox; }
    bool IsLayoutGrid() const { return kind == BoxKind::Grid; }
    bool IsTable() const { return kind == BoxKind::Table; }
    bool IsTableCell() const { return kind == BoxKind::TableCell; }
    bool IsReplaced() const { return kind == BoxKind::Replaced; }
    /* a block container: holds block-level boxes, or lines of inline-level ones */
    bool IsBlockContainer() const
    {
        return kind == BoxKind::BlockFlow || kind == BoxKind::View || kind == BoxKind::TableCell ||
               kind == BoxKind::TableCaption;
    }
    /* in-flow: neither floating nor out of flow */
    bool IsInFlow() const { return !IsFloatingOrOutOfFlowPositioned(); }

    void append(Box *child);
    void insert_before(Box *child, Box *before); /* before nullptr: append */
    void remove(Box *child);
};

} // namespace aperture::css

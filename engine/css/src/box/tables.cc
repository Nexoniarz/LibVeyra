/* Table fix-up (css-tables-3 3.3 "fixup-algorithm"): run on the built tree
 * so every table part sits where table layout expects it.
 *
 * After Ladybird's TreeBuilder::fixup_tables (Libraries/LibWeb/Layout/
 * TreeBuilder.cpp at 41ebdb39125d; Copyright (c) 2018-present, the Ladybird
 * developers; BSD-2-Clause: engine/css/LICENSE.ladybird): remove irrelevant
 * boxes, generate missing child wrappers, generate missing parents. Also
 * its step 1.3 (white space between two table-internal siblings), a FIXME
 * there. Not here: Ladybird's table-wrapper box and missing-cells fix-up,
 * as LayoutNG's table layout has no wrapper box and fills missing cells
 * itself. */
#include "tables.h"

#include <vector>

namespace aperture::css {

namespace {

bool is_column_group(const Box &b) { return b.kind == BoxKind::TableColumn && b.style->get(PropertyId::Display).is(ValueId::TableColumnGroup); }
bool is_column(const Box &b) { return b.kind == BoxKind::TableColumn && !is_column_group(b); }
bool is_section(const Box &b) { return b.kind == BoxKind::TableSection; }
bool is_row(const Box &b) { return b.kind == BoxKind::TableRow; }
bool is_cell(const Box &b) { return b.kind == BoxKind::TableCell; }
bool is_caption(const Box &b) { return b.kind == BoxKind::TableCaption; }
bool is_table(const Box &b) { return b.kind == BoxKind::Table; }

/* a table-non-root box: any table part but the table itself */
bool non_root(const Box &b)
{
    return is_section(b) || is_row(b) || b.kind == BoxKind::TableColumn || is_cell(b) || is_caption(b);
}
bool proper_table_child(const Box &b) { return is_section(b) || is_row(b) || b.kind == BoxKind::TableColumn || is_caption(b); }
/* a tabular container: one whose children table layout arranges */
bool tabular_container(const Box &b) { return is_table(b) || is_row(b) || is_section(b); }

/* collapsible white space only: a text box of it, or an anonymous block of such */
bool ignorable_white_space(const Box &b)
{
    auto blank = [](const Box &t) {
        if (t.kind != BoxKind::Text || !t.style->get(PropertyId::WhiteSpaceCollapse).is(ValueId::Collapse))
            return false;
        for (char c : t.text)
            if (!(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'))
                return false;
        return true;
    };
    if (blank(b))
        return true;
    if (b.IsAnonymous() && b.kind == BoxKind::BlockFlow && b.first_child) {
        for (const Box *c = b.first_child; c; c = c->next)
            if (!blank(*c))
                return false;
        return true;
    }
    return false;
}

template <class F> void each_box(Box *b, F &&f)
{
    f(b);
    for (Box *c = b->first_child; c;) {
        Box *next = c->next; /* f may restructure under c, never c's siblings */
        each_box(c, f);
        c = next;
    }
}

class Fixup {
  public:
    explicit Fixup(const AnonymousFactory &make) : make_(make) {}

    void run(Box *root)
    {
        remove_irrelevant(root);
        /* 2. missing child wrappers, table by table, then groups, then rows */
        each_box(root, [&](Box *b) {
            if (is_table(*b))
                wrap_sequences(b, [](const Box &c) { return !proper_table_child(c); }, ValueId::TableRow,
                               BoxKind::TableRow);
        });
        each_box(root, [&](Box *b) {
            if (is_section(*b))
                wrap_sequences(b, [](const Box &c) { return !is_row(c); }, ValueId::TableRow, BoxKind::TableRow);
        });
        each_box(root, [&](Box *b) {
            if (is_row(*b))
                wrap_sequences(b, [](const Box &c) { return !is_cell(c); }, ValueId::TableCell, BoxKind::TableCell);
        });
        /* 3. missing parents */
        each_box(root, [&](Box *b) {
            if (!is_row(*b))
                wrap_sequences(b, is_cell, ValueId::TableRow, BoxKind::TableRow);
            ValueId table = b->IsLayoutInline() ? ValueId::InlineTable : ValueId::Table;
            if (!is_section(*b) && !is_table(*b))
                wrap_sequences(b, is_row, table, BoxKind::Table);
            if (!is_column_group(*b) && !is_table(*b))
                wrap_sequences(b, is_column, table, BoxKind::Table);
            if (!is_table(*b))
                wrap_sequences(
                    b, [](const Box &c) { return is_section(c) || is_column_group(c) || is_caption(c); }, table,
                    BoxKind::Table);
        });
    }

  private:
    /* 1. remove irrelevant boxes */
    void remove_irrelevant(Box *root)
    {
        std::vector<Box *> doomed;
        each_box(root, [&](Box *b) {
            for (Box *c = b->first_child; c; c = c->next) {
                if (is_column(*b) || (is_column_group(*b) && !is_column(*c)))
                    doomed.push_back(c); /* children of columns; of column groups, but columns */
                else if (tabular_container(*b) && ignorable_white_space(*c)) {
                    bool p = c->prev && non_root(*c->prev), n = c->next && non_root(*c->next);
                    /* white space between two table-non-root siblings, or first or
                       last with such a sibling (or none) */
                    if ((p && n) || (!c->prev && (!c->next || n)) || (!c->next && (!c->prev || p)))
                        doomed.push_back(c);
                }
            }
        });
        for (Box *b : doomed)
            if (b->parent)
                b->parent->remove(b);
    }

    /* each run of consecutive children matching (white space carried along
       once a run has begun; runs of white space only left alone) goes into a
       new anonymous box */
    template <class M> void wrap_sequences(Box *parent, M matches, ValueId display, BoxKind kind)
    {
        std::vector<Box *> run;
        auto flush = [&](Box *before) {
            bool all_blank = true;
            for (Box *b : run)
                all_blank = all_blank && ignorable_white_space(*b);
            if (!run.empty() && !all_blank) {
                Box *wrapper = make_(parent, display, kind);
                for (Box *b : run) {
                    parent->remove(b);
                    wrapper->append(b);
                }
                parent->insert_before(wrapper, before);
            }
            run.clear();
        };
        for (Box *c = parent->first_child; c;) {
            Box *next = c->next;
            if (matches(*c) || (!run.empty() && ignorable_white_space(*c)))
                run.push_back(c);
            else
                flush(c);
            c = next;
        }
        flush(nullptr);
    }

    const AnonymousFactory &make_;
};

} // namespace

void fixup_tables(Box *root, const AnonymousFactory &make) { Fixup(make).run(root); }

} // namespace aperture::css

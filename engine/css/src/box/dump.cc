/* The box tree as text, and its invariants: see box_tree.h. Ours; the
 * format is in the spirit of Blink's ShowLayoutTree (one box a line,
 * indented by depth). */
#include "box_tree.h"

namespace aperture::css {

namespace {

const char *pseudo_name(PseudoElement p)
{
    switch (p) {
    case PseudoElement::Before: return "::before";
    case PseudoElement::After: return "::after";
    case PseudoElement::Marker: return "::marker";
    case PseudoElement::FirstLetter: return "::first-letter";
    default: return "::pseudo";
    }
}

void quoted(std::string &out, const std::string &text)
{
    out += '"';
    size_t n = 0;
    for (char c : text) {
        if (++n > 40) {
            out += "...";
            break;
        }
        if (c == '\n')
            out += "\\n";
        else if (c == '\t')
            out += "\\t";
        else if (c == '"' || c == '\\')
            out += '\\', out += c;
        else
            out += c;
    }
    out += '"';
}

void dump_box(const Box &b, int depth, std::string &out)
{
    out.append(size_t(depth) * 2, ' ');
    out += box_kind_name(b.kind);
    if (b.node && b.node->name) {
        out += " <";
        out += b.node->name;
        out += '>';
    } else if (b.pseudo) {
        out += ' ';
        out += pseudo_name(*b.pseudo);
    } else if (b.IsAnonymous()) {
        out += " (anonymous)";
    }
    if (b.kind == BoxKind::Text) {
        out += ' ';
        quoted(out, b.text);
    }
    std::string flags;
    auto flag = [&](bool on, const char *name) {
        if (on)
            flags += flags.empty() ? name : std::string(" ") + name;
    };
    if (b.kind != BoxKind::Text && b.kind != BoxKind::LineBreak) {
        flag(b.IsInline() && !b.IsBlockInInline(), "inline");
        flag(b.IsAtomicInlineLevel(), "atomic");
        flag(b.IsBlockContainer() && b.ChildrenInline() && b.first_child, "children-inline");
        flag(b.IsBlockInInline(), "block-in-inline");
        flag(b.IsFloating(), "float");
        flag(b.IsOutOfFlowPositioned(), "out-of-flow");
        flag(b.IsListItem(), "list-item");
    }
    if (!flags.empty())
        out += " [" + flags + "]";
    out += '\n';
    for (const Box *c = b.first_child; c; c = c->next)
        dump_box(*c, depth + 1, out);
}

std::string name_of(const Box &b)
{
    std::string n = box_kind_name(b.kind);
    if (b.node && b.node->name)
        n += std::string(" <") + b.node->name + ">";
    return n;
}

void check_box(const Box &b, std::vector<std::string> &problems)
{
    const Box *prev = nullptr;
    bool any_inline = false, any_block = false;
    for (const Box *c = b.first_child; c; prev = c, c = c->next) {
        if (c->parent != &b || c->prev != prev)
            problems.push_back("bad links under " + name_of(b));
        if (c->IsInFlow()) {
            if (c->IsInline() && !c->IsBlockInInline())
                any_inline = true;
            else
                any_block = true;
        }
        check_box(*c, problems);
    }
    if (prev != b.last_child)
        problems.push_back("bad last child of " + name_of(b));
    if ((b.kind == BoxKind::Text || b.kind == BoxKind::LineBreak || b.kind == BoxKind::Replaced ||
         b.kind == BoxKind::FormControl) &&
        b.first_child)
        problems.push_back(name_of(b) + " has children");
    if (b.IsBlockContainer()) {
        if (any_inline && any_block)
            problems.push_back(name_of(b) + " mixes block-level and inline-level children");
        if (any_block && b.ChildrenInline())
            problems.push_back(name_of(b) + " says children-inline but holds blocks");
        if (any_inline && !b.ChildrenInline())
            problems.push_back(name_of(b) + " holds inline content but isn't children-inline");
    }
    if (b.IsLayoutInline())
        for (const Box *c = b.first_child; c; c = c->next)
            if (c->IsInFlow() && !c->IsInline() )
                problems.push_back(name_of(b) + " holds a block-level box outside a block-in-inline wrapper");
    if (!b.style)
        problems.push_back(name_of(b) + " has no style");
}

} // namespace

std::string BoxTree::dump() const
{
    std::string out;
    if (view_)
        dump_box(*view_, 0, out);
    return out;
}

std::vector<std::string> BoxTree::check() const
{
    std::vector<std::string> problems;
    if (view_)
        check_box(*view_, problems);
    return problems;
}

} // namespace aperture::css

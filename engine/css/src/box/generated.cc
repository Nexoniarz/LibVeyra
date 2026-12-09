/* Generated content: see generated.h */
#include "generated.h"

#include <algorithm>

namespace aperture::css {

namespace {

bool same(const Counter &a, const Counter &b) { return a.name == b.name && a.origin == b.origin; }

/* a counter list item ([name value] or [reversed(name) value?]): its name, value and whether reversed */
bool counter_item(const Value &item, std::string &name, std::optional<long long> &value, bool &reversed)
{
    if (item.kind != ValueKind::List || item.items.empty())
        return false;
    const Value &n = item.items[0];
    reversed = false;
    if (n.kind == ValueKind::CustomIdent) {
        name = n.text;
    } else if (n.kind == ValueKind::Function && n.id == ValueId::Reversed && !n.items.empty() &&
               n.items[0].kind == ValueKind::CustomIdent) {
        name = n.items[0].text;
        reversed = true;
    } else {
        return false;
    }
    value.reset();
    if (item.items.size() > 1 && item.items[1].kind == ValueKind::Numeric)
        value = static_cast<long long>(item.items[1].number);
    return true;
}

Counter *innermost(CounterSet &set, const std::string &name)
{
    for (auto it = set.rbegin(); it != set.rend(); ++it)
        if (it->name == name)
            return &*it;
    return nullptr;
}

/* css-lists-3 "instantiate a counter": a counter of the same name from
   this element or a previous sibling's scope ends here */
void instantiate(CounterSet &set, const std::string &name, const void *origin, long long value, bool reversed)
{
    if (Counter *c = innermost(set, name); c && c->origin == origin)
        set.erase(set.begin() + (c - set.data()));
    set.push_back(Counter { name, origin, value, reversed });
}

std::string open_quote(const Value &quotes, int depth, bool open)
{
    /* auto: English curly quotes (a language table would refine it) */
    static const char *const kAuto[] = { "“", "”", "‘", "’" };
    if (quotes.is(ValueId::None))
        return {};
    if (quotes.kind == ValueKind::List && quotes.items.size() >= 2) {
        size_t pairs = quotes.items.size() / 2;
        size_t i = std::min(size_t(depth), pairs - 1) * 2 + (open ? 0 : 1);
        return quotes.items[i].text;
    }
    size_t pair = std::min(depth, 1);
    return kAuto[pair * 2 + (open ? 0 : 1)];
}

} // namespace

CounterSet inherit_counters(const CounterSet &parent, const CounterSet &sibling, const CounterSet &preceding)
{
    /* the parent's counters (its nested stacks whole), then the preceding
       sibling's it doesn't have (a scope a sibling opened), by name and creator */
    CounterSet out = parent;
    for (const Counter &c : sibling)
        if (std::none_of(out.begin(), out.end(), [&](const Counter &o) { return same(o, c); }))
            out.push_back(c);
    for (Counter &c : out)
        for (const Counter &p : preceding)
            if (same(c, p))
                c.value = p.value;
    return out;
}

void apply_counters(CounterSet &set, const ComputedStyle &style, const void *origin, bool list_item)
{
    std::string name;
    std::optional<long long> value;
    bool reversed;
    const Value &reset = style.get(PropertyId::CounterReset);
    if (reset.kind == ValueKind::List)
        for (const Value &item : reset.items)
            if (counter_item(item, name, value, reversed))
                instantiate(set, name, origin, value.value_or(0), reversed);
    const Value &setv = style.get(PropertyId::CounterSet);
    if (setv.kind == ValueKind::List)
        for (const Value &item : setv.items)
            if (counter_item(item, name, value, reversed)) {
                if (Counter *c = innermost(set, name))
                    c->value = value.value_or(0);
                else
                    instantiate(set, name, origin, value.value_or(0), false);
            }
    bool list_item_given = false;
    const Value &inc = style.get(PropertyId::CounterIncrement);
    if (inc.kind == ValueKind::List)
        for (const Value &item : inc.items)
            if (counter_item(item, name, value, reversed)) {
                list_item_given = list_item_given || name == "list-item";
                Counter *c = innermost(set, name);
                if (!c) {
                    instantiate(set, name, origin, 0, false);
                    c = &set.back();
                }
                c->value += value.value_or(1);
            }
    if (list_item && !list_item_given) {
        Counter *c = innermost(set, "list-item");
        if (!c) {
            instantiate(set, "list-item", origin, 0, false);
            c = &set.back();
        }
        c->value += c->reversed ? -1 : 1;
    }
}

long long counter_value(CounterSet &set, const std::string &name, const void *origin)
{
    if (Counter *c = innermost(set, name))
        return c->value;
    instantiate(set, name, origin, 0, false);
    return 0;
}

std::vector<ContentPart> content_parts(const Value &content, CounterSet &set, const void *origin,
                                       const ComputedStyle &style, QuoteState &quotes, const CounterStyles &styles)
{
    std::vector<ContentPart> out;
    if (content.kind != ValueKind::SlashList || content.items.empty())
        return out;
    auto text = [&](std::string s) {
        if (!s.empty())
            out.push_back(ContentPart { false, std::move(s), Value {} });
    };
    for (const Value &part : content.items[0].items) {
        switch (part.kind) {
        case ValueKind::String: text(part.text); break;
        case ValueKind::Url:
        case ValueKind::Gradient: out.push_back(ContentPart { true, part.text, part }); break;
        case ValueKind::Function:
            if ((part.id == ValueId::Counter || part.id == ValueId::Counters) && !part.items.empty() &&
                part.items[0].kind == ValueKind::CustomIdent) {
                const std::string &name = part.items[0].text;
                bool plural = part.id == ValueId::Counters;
                std::string sep = plural && part.items.size() > 1 ? part.items[1].text : "";
                const Value *style_v = part.items.size() > (plural ? 2u : 1u) ? &part.items[plural ? 2 : 1] : nullptr;
                auto repr = [&](long long v) {
                    if (!style_v)
                        return styles.representation("decimal", v);
                    if (style_v->kind == ValueKind::Function)
                        return styles.representation(*style_v, v);
                    return styles.representation(style_v->kind == ValueKind::CustomIdent ? style_v->text
                                                                                          : std::string(value_name(style_v->id)),
                                                 v);
                };
                if (!plural) {
                    text(repr(counter_value(set, name, origin)));
                } else {
                    counter_value(set, name, origin); /* instantiates one when there's none */
                    std::string joined;
                    bool first = true;
                    for (const Counter &c : set)
                        if (c.name == name) {
                            joined += (first ? "" : sep) + repr(c.value);
                            first = false;
                        }
                    text(joined);
                }
            } else if (part.id == ValueId::Image || part.id == ValueId::ImageSet || part.id == ValueId::CrossFade) {
                out.push_back(ContentPart { true, "", part });
            }
            break;
        case ValueKind::Keyword: {
            const Value &q = style.get(PropertyId::Quotes);
            switch (part.id) {
            case ValueId::OpenQuote: text(open_quote(q, quotes.depth++, true)); break;
            case ValueId::CloseQuote:
                if (quotes.depth > 0)
                    text(open_quote(q, --quotes.depth, false));
                break;
            case ValueId::NoOpenQuote: quotes.depth++; break;
            case ValueId::NoCloseQuote:
                if (quotes.depth > 0)
                    quotes.depth--;
                break;
            default: break;
            }
            break;
        }
        default: break;
        }
    }
    return out;
}

std::string marker_text(const ComputedStyle &style, long long value, const CounterStyles &styles)
{
    const Value &type = style.get(PropertyId::ListStyleType);
    if (type.is(ValueId::None))
        return {};
    if (type.kind == ValueKind::String)
        return type.text;
    if (type.kind == ValueKind::Function && type.id == ValueId::Symbols)
        return styles.representation(type, value, true);
    std::string name = type.kind == ValueKind::CustomIdent ? type.text : std::string(value_name(type.id));
    return styles.marker(name, value);
}

} // namespace aperture::css

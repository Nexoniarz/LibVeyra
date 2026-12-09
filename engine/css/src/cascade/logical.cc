/* See logical.h */
#include "logical.h"

#include <string>
#include <vector>

namespace veyra::css {

namespace {

/* side of the box a logical (axis, edge) names: axis 'b' block or 'i' inline, edge 's' or 'e' */
const char *side(char axis, char edge, const WritingContext &c)
{
    bool start = edge == 's';
    if (!c.vertical) {
        if (axis == 'b') return start ? "top" : "bottom";
        bool left = start != c.rtl;
        return left ? "left" : "right";
    }
    if (axis == 'b') {
        bool right = start == c.rl;
        return right ? "right" : "left";
    }
    bool top = start != c.rtl;
    return top ? "top" : "bottom";
}

std::vector<PropertyId> build(const WritingContext &c)
{
    std::vector<PropertyId> map(kPropertyCount);
    for (size_t i = 0; i < kPropertyCount; i++)
        map[i] = static_cast<PropertyId>(i);
    auto set = [&](const std::string &logical, const std::string &physical) {
        PropertyId l = property_by_name(logical), p = property_by_name(physical);
        if (l != PropertyId::Invalid && p != PropertyId::Invalid)
            map[static_cast<size_t>(l)] = p;
    };
    const char axes[2] = { 'b', 'i' };
    const char *axis_name[2] = { "block", "inline" };
    const char edges[2] = { 's', 'e' };
    const char *edge_name[2] = { "start", "end" };
    for (int a = 0; a < 2; a++)
        for (int e = 0; e < 2; e++) {
            std::string logical = std::string(axis_name[a]) + "-" + edge_name[e];
            std::string s = side(axes[a], edges[e], c);
            for (const char *p : { "margin", "padding", "scroll-margin", "scroll-padding" })
                set(std::string(p) + "-" + logical, std::string(p) + "-" + s);
            set("inset-" + logical, s);
            for (const char *w : { "width", "style", "color" })
                set("border-" + logical + "-" + w, "border-" + s + "-" + w);
        }
    /* sizes: the inline axis is horizontal in a horizontal mode */
    const char *inline_size = c.vertical ? "height" : "width", *block_size = c.vertical ? "width" : "height";
    set("inline-size", inline_size);
    set("block-size", block_size);
    set("min-inline-size", std::string("min-") + inline_size);
    set("min-block-size", std::string("min-") + block_size);
    set("max-inline-size", std::string("max-") + inline_size);
    set("max-block-size", std::string("max-") + block_size);
    /* corners: border-<block edge>-<inline edge>-radius */
    for (int b = 0; b < 2; b++)
        for (int i = 0; i < 2; i++) {
            std::string bs = side('b', edges[b], c), is = side('i', edges[i], c);
            bool b_vertical = bs == "top" || bs == "bottom";
            std::string v = b_vertical ? bs : is, h = b_vertical ? is : bs;
            set(std::string("border-") + edge_name[b] + "-" + edge_name[i] + "-radius", "border-" + v + "-" + h + "-radius");
        }
    return map;
}

} // namespace

PropertyId logical_to_physical(PropertyId id, const WritingContext &context)
{
    static std::vector<PropertyId> tables[8];
    std::vector<PropertyId> &t = tables[context.index()];
    if (t.empty())
        t = build(context);
    return t[static_cast<size_t>(id)];
}

} // namespace veyra::css

/* ContainerInfo from a computed style: see computed.h. Ours. */
#include "computed.h"

namespace aperture::css {

namespace {

std::optional<double> px(const Value &v)
{
    if (v.kind == ValueKind::Numeric && v.unit == Unit::Px)
        return v.number;
    return std::nullopt;
}

/* the content box's size along one axis from the computed width or height:
   less padding and borders under box-sizing: border-box (all must be fixed) */
std::optional<double> content_size(const ComputedStyle &s, PropertyId size, PropertyId pad_a, PropertyId pad_b,
                                   PropertyId border_a, PropertyId border_b, PropertyId style_a, PropertyId style_b)
{
    std::optional<double> v = px(s.get(size));
    if (!v || !s.get(PropertyId::BoxSizing).is(ValueId::BorderBox))
        return v;
    std::optional<double> pa = px(s.get(pad_a)), pb = px(s.get(pad_b));
    if (!pa || !pb)
        return std::nullopt;
    double borders = 0;
    for (auto [width, style] : { std::pair { border_a, style_a }, std::pair { border_b, style_b } }) {
        const Value &st = s.get(style);
        if (st.is(ValueId::None) || st.is(ValueId::Hidden))
            continue; /* a border with no style has no width */
        const Value &w = s.get(width);
        if (std::optional<double> b = px(w))
            borders += *b;
        else if (w.is(ValueId::Thin))
            borders += 1;
        else if (w.is(ValueId::Medium))
            borders += 3;
        else if (w.is(ValueId::Thick))
            borders += 5;
        else
            return std::nullopt;
    }
    return std::max(0.0, *v - *pa - *pb - borders);
}

} // namespace

ContainerInfo container_info(const ComputedStyle &style, const ComputedStyle *root)
{
    ContainerInfo c;
    auto has = [](const Value &v, ValueId id) {
        if (v.is(id))
            return true;
        for (const Value &i : v.items)
            if (i.is(id))
                return true;
        return false;
    };
    const Value &type = style.get(PropertyId::ContainerType);
    c.size = has(type, ValueId::Size);
    c.inline_size = has(type, ValueId::InlineSize);
    c.scroll_state = has(type, ValueId::ScrollState);
    const Value &names = style.get(PropertyId::ContainerName);
    if (names.kind == ValueKind::CustomIdent)
        c.names.push_back(names.text);
    for (const Value &n : names.items)
        if (n.kind == ValueKind::CustomIdent)
            c.names.push_back(n.text);
    c.vertical = style.direction().mode != WritingMode::HorizontalTb;
    using P = PropertyId;
    c.width = content_size(style, P::Width, P::PaddingLeft, P::PaddingRight, P::BorderLeftWidth, P::BorderRightWidth,
                           P::BorderLeftStyle, P::BorderRightStyle);
    c.height = content_size(style, P::Height, P::PaddingTop, P::PaddingBottom, P::BorderTopWidth,
                            P::BorderBottomWidth, P::BorderTopStyle, P::BorderBottomStyle);
    c.font_size = style.font_size();
    c.root_font_size = root ? root->font_size() : style.font_size();
    const CustomProperties *custom = &style.custom();
    c.custom = [custom](std::string_view name) -> std::optional<std::string> {
        auto it = custom->find(name);
        if (it == custom->end())
            return std::nullopt;
        return it->second.text;
    };
    return c;
}

} // namespace aperture::css

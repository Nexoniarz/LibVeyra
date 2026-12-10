/* Shorthands: how a value spreads onto longhands, and parse_declaration, the whole of a
 * declaration's value (CSS-wide keywords, var(), shorthands, then longhands). */
#include "longhands.h"

#include "color.h"
#include "spec_only.h"
#include "strings.h"

#include <algorithm>
#include <functional>
#include <string>

namespace veyra::css {

namespace {

using P = PropertyId;
using V = ValueId;

bool ends_with(std::string_view s, std::string_view suffix)
{
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

std::vector<PropertyId> longhands_of(PropertyId shorthand)
{
    PropertyList l = property_longhands(shorthand);
    return std::vector<PropertyId>(l.begin(), l.end());
}

/* a longhand of the shorthand by its name's end ("-width") */
std::vector<PropertyId> with_suffix(PropertyId shorthand, std::string_view suffix)
{
    std::vector<PropertyId> out;
    for (PropertyId l : longhands_of(shorthand))
        if (ends_with(property_name(l), suffix) && property_name(l).substr(0, 12) != "border-image")
            out.push_back(l);
    return out;
}

void set_all(std::vector<Longhand> &out, PropertyId shorthand, const std::vector<PropertyId> &targets, const Value &v)
{
    for (PropertyId t : targets)
        add_longhand(out, t, shorthand, v);
}

/* every longhand of the shorthand not yet set gets its initial value */
void fill_initial(std::vector<Longhand> &out, PropertyId shorthand, size_t from)
{
    for (PropertyId l : longhands_of(shorthand)) {
        bool set = false;
        for (size_t i = from; i < out.size(); i++)
            set = set || out[i].id == l;
        if (!set)
            add_longhand(out, l, shorthand, Value::implicit_initial());
    }
}

/* one to four values on the sides, in the order top right bottom left */
bool four_sides(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    std::vector<PropertyId> l = longhands_of(sh);
    if (l.size() != 4)
        return false;
    LocalContext local;
    std::vector<Value> v;
    while (v.size() < 4 && !s.at_end()) {
        Maybe x = parse_longhand(l[0], s, c, local);
        if (!x)
            break;
        v.push_back(std::move(*x));
    }
    if (v.empty())
        return false;
    const Value &top = v[0], &right = v.size() > 1 ? v[1] : v[0], &bottom = v.size() > 2 ? v[2] : v[0],
                &left = v.size() > 3 ? v[3] : right;
    add_longhand(out, l[0], sh, top);
    add_longhand(out, l[1], sh, right);
    add_longhand(out, l[2], sh, bottom);
    add_longhand(out, l[3], sh, left);
    return true;
}

/* one or two values onto two longhands; the second is the first when left out */
bool two_values(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    std::vector<PropertyId> l = longhands_of(sh);
    if (l.size() != 2)
        return false;
    LocalContext local;
    Maybe a = parse_longhand(l[0], s, c, local);
    if (!a)
        return false;
    Maybe b = s.at_end() ? std::nullopt : parse_longhand(l[1], s, c, local);
    add_longhand(out, l[0], sh, *a);
    add_longhand(out, l[1], sh, b ? std::move(*b) : std::move(*a));
    return true;
}

/* values of several grammars, each at most once, in any order; each group's value goes to all its targets */
struct Group {
    PropertyId grammar;
    std::vector<PropertyId> targets;
};

bool any_order(PropertyId sh, Stream &s, const Context &c, const std::vector<Group> &groups,
               std::vector<Longhand> &out)
{
    size_t from = out.size();
    std::vector<bool> done(groups.size());
    LocalContext local;
    bool any = false;
    while (!s.at_end()) {
        bool progressed = false;
        for (size_t i = 0; i < groups.size() && !progressed; i++) {
            if (done[i])
                continue;
            size_t at = s.save();
            Maybe v = parse_longhand(groups[i].grammar, s, c, local);
            if (!v) {
                s.restore(at);
                continue;
            }
            if (v->kind == ValueKind::Keyword && v->id == V::None && false)
                continue;
            set_all(out, sh, groups[i].targets, *v);
            done[i] = progressed = any = true;
        }
        if (!progressed)
            break;
    }
    if (!any)
        return false;
    fill_initial(out, sh, from);
    return true;
}

/* ---- individual shorthands ---- */

bool border_all(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out,
                const std::vector<PropertyId> &widths, const std::vector<PropertyId> &styles,
                const std::vector<PropertyId> &colors)
{
    if (widths.empty() || styles.empty() || colors.empty())
        return false;
    return any_order(sh, s, c, { { widths[0], widths }, { styles[0], styles }, { colors[0], colors } }, out);
}

/* the corner radii: <lp>{1,4} [ / <lp>{1,4} ]? onto top-left top-right bottom-right bottom-left */
bool border_radius(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    auto set = [&](std::vector<Value> &r) {
        while (r.size() < 4 && !s.at_end() && s.peek().type != TokenType::Delimiter) {
            Maybe x = consume_length_or_percent(s, c, ValueRange::NonNegative);
            if (!x)
                break;
            r.push_back(std::move(*x));
        }
        if (r.empty())
            return false;
        if (r.size() < 2) r.push_back(r[0]);
        if (r.size() < 3) r.push_back(r[0]);
        if (r.size() < 4) r.push_back(r[1]);
        return true;
    };
    std::vector<Value> h, v;
    if (!set(h))
        return false;
    if (consume_slash(s)) {
        if (!set(v))
            return false;
    } else {
        v = h;
    }
    std::vector<PropertyId> l = longhands_of(sh);
    if (l.size() != 4)
        return false;
    for (int i = 0; i < 4; i++)
        add_longhand(out, l[static_cast<size_t>(i)], sh, Value::pair(h[static_cast<size_t>(i)], v[static_cast<size_t>(i)]));
    return true;
}

bool flex(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    if (Maybe k = consume_ident_of(s, V::None)) {
        add_longhand(out, P::FlexGrow, sh, Value::numeric(0, Unit::Number));
        add_longhand(out, P::FlexShrink, sh, Value::numeric(0, Unit::Number));
        add_longhand(out, P::FlexBasis, sh, Value::keyword(V::Auto));
        return true;
    }
    Maybe grow, shrink, basis;
    bool adjacent = false; /* the last thing taken was the grow factor, so a number may be the shrink factor */
    while (!s.at_end()) {
        const Token &t = s.peek();
        if (t.type == TokenType::Number) {
            if (!grow) {
                grow = consume_number(s, c, ValueRange::NonNegative);
                if (!grow) return false;
                adjacent = true;
                continue;
            }
            if (!shrink && adjacent) {
                shrink = consume_number(s, c, ValueRange::NonNegative);
                if (!shrink) return false;
                adjacent = false;
                continue;
            }
            if (!basis && t.number == 0) { /* a unitless zero is a length */
                s.consume_including_ws();
                basis = Value::numeric(0, Unit::Px);
                adjacent = false;
                continue;
            }
            break;
        }
        adjacent = false;
        if (basis)
            break;
        if ((basis = consume_length_or_percent(s, c, ValueRange::NonNegative, UnitlessQuirk::Forbid, AllowCalcSize::WithAutoAndContent)))
            continue;
        if ((basis = consume_ident_of(s, V::Auto, V::Content, V::MinContent, V::MaxContent, V::FitContent, V::Stretch)))
            continue;
        break;
    }
    if (!s.at_end())
        return false;
    if (!grow && !basis)
        return false;
    /* a lone number is the grow factor, and the basis is then 0% */
    add_longhand(out, P::FlexGrow, sh, grow ? *grow : Value::numeric(1, Unit::Number));
    add_longhand(out, P::FlexShrink, sh, shrink ? *shrink : Value::numeric(1, Unit::Number));
    add_longhand(out, P::FlexBasis, sh, basis ? *basis : Value::numeric(0, Unit::Percentage));
    return true;
}

bool font(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    size_t from = out.size();
    LocalContext local;
    /* system fonts: caption, icon, menu, ... */
    if (Maybe k = consume_ident_of(s, V::Caption, V::Icon, V::Menu, V::MessageBox, V::SmallCaption, V::StatusBar)) {
        if (!s.at_end())
            return false;
        Value v;
        v.kind = ValueKind::PendingSystemFont;
        v.id = k->id;
        for (PropertyId l : longhands_of(sh))
            add_longhand(out, l, sh, v);
        return true;
    }
    Maybe style, weight, caps, stretch;
    bool normal_seen = false;
    for (int i = 0; i < 4; i++) {
        if (Maybe k = consume_ident_of(s, V::Normal)) {
            normal_seen = true;
            continue;
        }
        if (!style && (style = parse_longhand(P::FontStyle, s, c, local)))
            continue;
        if (!caps && (caps = consume_ident_of(s, V::SmallCaps)))
            continue;
        if (!weight && (weight = parse_longhand(P::FontWeight, s, c, local)))
            continue;
        if (!stretch && (stretch = parse_longhand(P::FontStretch, s, c, local)))
            continue;
        break;
    }
    (void)normal_seen;
    Maybe size = parse_longhand(P::FontSize, s, c, local);
    if (!size)
        return false;
    Maybe line_height;
    if (consume_slash(s)) {
        line_height = parse_longhand(P::LineHeight, s, c, local);
        if (!line_height)
            return false;
    }
    Maybe family = parse_longhand(P::FontFamily, s, c, local);
    if (!family)
        return false;
    if (style) add_longhand(out, P::FontStyle, sh, *style);
    if (weight) add_longhand(out, P::FontWeight, sh, *weight);
    if (stretch) add_longhand(out, P::FontStretch, sh, *stretch);
    if (caps) add_longhand(out, P::FontVariantCaps, sh, *caps);
    add_longhand(out, P::FontSize, sh, *size);
    if (line_height) add_longhand(out, P::LineHeight, sh, *line_height);
    add_longhand(out, P::FontFamily, sh, *family);
    fill_initial(out, sh, from);
    return true;
}


/* background position: 1 or 2 of left/right/top/bottom/center/<lp>, or 3 or 4 with edge offsets
   (right 10px bottom 5px): the axis values are a keyword, a length, or a List of keyword and offset */
bool bg_position(Stream &s, const Context &c, Value &x, Value &y)
{
    auto kw = [&]() -> Maybe { return consume_ident_of(s, V::Left, V::Right, V::Top, V::Bottom, V::Center); };
    auto lpv = [&]() -> Maybe { return consume_length_or_percent(s, c, ValueRange::All, UnitlessQuirk::Allow); };
    auto is_y = [](const Maybe &m) { return m && m->kind == ValueKind::Keyword && (m->id == V::Top || m->id == V::Bottom); };
    auto is_x = [](const Maybe &m) { return m && m->kind == ValueKind::Keyword && (m->id == V::Left || m->id == V::Right); };

    size_t start = s.save();
    /* the edge-offset forms: keyword [lp]? keyword [lp]? with at least one offset */
    if (Maybe k1 = kw()) {
        Maybe o1 = lpv();
        size_t after1 = s.save();
        Maybe k2 = kw();
        if (k2) {
            Maybe o2 = lpv();
            if (o1 && o2) {
                if (k1->id == V::Center && o1) return false;
                if (k2->id == V::Center && o2) return false;
                bool swap = is_y(k1) || is_x(k2);
                if ((is_y(k1) && is_y(k2)) || (is_x(k1) && is_x(k2))) return false;
                Maybe kx = swap ? k2 : k1, ky = swap ? k1 : k2, ox = swap ? o2 : o1, oy = swap ? o1 : o2;
                auto axis = [&](Maybe &k, Maybe &o) {
                    if (!o) return std::move(*k);
                    return Value::list(ValueKind::List, { std::move(*k), std::move(*o) });
                };
                x = axis(kx, ox);
                y = axis(ky, oy);
                return true;
            }
        }
        s.restore(after1);
        (void)after1;
    }
    s.restore(start);

    auto item = [&]() -> Maybe {
        if (Maybe k = kw())
            return k;
        return lpv();
    };
    Maybe a = item();
    if (!a)
        return false;
    Maybe b = item();
    if (!b) {
        if (is_y(a)) { x = Value::keyword(V::Center); y = std::move(*a); }
        else { x = std::move(*a); y = Value::keyword(V::Center); }
        return true;
    }
    auto is_c = [](const Maybe &m) { return m && m->kind == ValueKind::Keyword && m->id == V::Center; };
    auto is_kw = [&](const Maybe &m) { return is_x(m) || is_y(m) || is_c(m); };
    if (is_y(a) || is_x(b)) {
        /* keywords in the other order: both must be keywords (`bottom 10%` is not a position) */
        if (!is_kw(a) || !is_kw(b)) return false;
        std::swap(a, b);
    }
    if (is_y(a) || is_x(b))
        return false;
    x = std::move(*a);
    y = std::move(*b);
    return true;
}

bool background(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    struct Layer {
        Maybe image, repeat, attachment, origin, clip, size;
        Maybe px, py;
        Maybe color;
    };
    std::vector<Layer> layers;
    size_t first = out.size();
    for (;;) {
        Layer l;
        bool any = false;
        while (!s.at_end() && s.peek().type != TokenType::Comma) {
            size_t at = s.save();
            if (!l.image && (l.image = consume_image_or_none(s, c))) {
                any = true;
                continue;
            }
            s.restore(at);
            if (!l.repeat) {
                if (Maybe r = consume_ident_of(s, V::RepeatX, V::RepeatY)) { l.repeat = r; any = true; continue; }
                if (Maybe a = consume_ident_of(s, V::Repeat, V::Space, V::Round, V::NoRepeat)) {
                    Maybe b = consume_ident_of(s, V::Repeat, V::Space, V::Round, V::NoRepeat);
                    l.repeat = b ? Value::pair(std::move(*a), std::move(*b), true) : std::move(*a);
                    any = true;
                    continue;
                }
            }
            if (!l.attachment && (l.attachment = consume_ident_of(s, V::Scroll, V::Fixed, V::Local))) { any = true; continue; }
            if (!l.origin) {
                if (Maybe b = consume_ident_of(s, V::BorderBox, V::PaddingBox, V::ContentBox)) {
                    l.origin = b;
                    Maybe b2 = consume_ident_of(s, V::BorderBox, V::PaddingBox, V::ContentBox);
                    l.clip = b2 ? b2 : b;
                    any = true;
                    continue;
                }
            }
            if (!l.px) {
                Value x, y;
                size_t p0 = s.save();
                if (bg_position(s, c, x, y)) {
                    l.px = x;
                    l.py = y;
                    any = true;
                    if (consume_slash(s)) {
                        Maybe w = consume_ident_of(s, V::Cover, V::Contain);
                        if (!w) {
                            w = consume_ident_of(s, V::Auto);
                            if (!w) w = consume_length_or_percent(s, c, ValueRange::NonNegative);
                            if (!w) return false;
                            Maybe h = consume_ident_of(s, V::Auto);
                            if (!h) h = consume_length_or_percent(s, c, ValueRange::NonNegative);
                            if (h) w = Value::pair(std::move(*w), std::move(*h), true);
                        }
                        l.size = w;
                    }
                    continue;
                }
                s.restore(p0);
            }
            if (!l.color && (l.color = consume_color(s, c))) { any = true; continue; }
            break;
        }
        if (!any)
            return false;
        layers.push_back(std::move(l));
        if (!consume_comma(s))
            break;
    }
    if (!s.at_end())
        return false;
    if (layers.back().color == std::nullopt) {
        /* fine: the color is initial */
    }
    for (size_t i = 0; i + 1 < layers.size(); i++)
        if (layers[i].color)
            return false; /* the color only on the last layer */
    auto collect = [&](auto member, Value initial) {
        std::vector<Value> items;
        for (Layer &l : layers) {
            Maybe &m = l.*member;
            items.push_back(m ? *m : initial);
        }
        return Value::list(ValueKind::CommaList, std::move(items));
    };
    add_longhand(out, P::BackgroundImage, sh, collect(&Layer::image, Value::keyword(V::None)));
    add_longhand(out, P::BackgroundPositionX, sh, collect(&Layer::px, Value::numeric(0, Unit::Percentage)));
    add_longhand(out, P::BackgroundPositionY, sh, collect(&Layer::py, Value::numeric(0, Unit::Percentage)));
    add_longhand(out, P::BackgroundSize, sh, collect(&Layer::size, Value::keyword(V::Auto)));
    add_longhand(out, P::BackgroundRepeat, sh, collect(&Layer::repeat, Value::keyword(V::Repeat)));
    add_longhand(out, P::BackgroundAttachment, sh, collect(&Layer::attachment, Value::keyword(V::Scroll)));
    add_longhand(out, P::BackgroundOrigin, sh, collect(&Layer::origin, Value::keyword(V::PaddingBox)));
    add_longhand(out, P::BackgroundClip, sh, collect(&Layer::clip, Value::keyword(V::BorderBox)));
    add_longhand(out, P::BackgroundColor, sh,
                 layers.back().color ? *layers.back().color : Value::implicit_initial());
    fill_initial(out, sh, first);
    return true;
}

bool mask(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    struct Layer {
        Maybe image, repeat, composite, mode, origin, clip, size;
        Maybe px, py;
    };
    std::vector<Layer> layers;
    size_t first = out.size();
    for (;;) {
        Layer l;
        bool any = false;
        while (!s.at_end() && s.peek().type != TokenType::Comma) {
            size_t at = s.save();
            if (!l.image && (l.image = consume_image_or_none(s, c))) {
                any = true;
                continue;
            }
            s.restore(at);
            if (!l.repeat) {
                if (Maybe r = consume_ident_of(s, V::RepeatX, V::RepeatY)) { l.repeat = r; any = true; continue; }
                if (Maybe a = consume_ident_of(s, V::Repeat, V::Space, V::Round, V::NoRepeat)) {
                    Maybe b = consume_ident_of(s, V::Repeat, V::Space, V::Round, V::NoRepeat);
                    l.repeat = b ? Value::pair(std::move(*a), std::move(*b), true) : std::move(*a);
                    any = true;
                    continue;
                }
            }
            if (!l.composite && (l.composite = consume_ident_of(s, V::Add, V::Subtract, V::Intersect, V::Exclude))) { any = true; continue; }
            if (!l.mode && (l.mode = consume_ident_of(s, V::Alpha, V::Luminance, V::MatchSource))) { any = true; continue; }
            if (!l.origin) {
                if (Maybe b = consume_ident_of(s, V::BorderBox, V::PaddingBox, V::ContentBox, V::MarginBox, V::FillBox, V::StrokeBox, V::ViewBox)) {
                    l.origin = b;
                    Maybe b2 = consume_ident_of(s, V::BorderBox, V::PaddingBox, V::ContentBox, V::MarginBox, V::FillBox, V::StrokeBox, V::ViewBox, V::NoClip);
                    l.clip = b2 ? b2 : b;
                    if (!b2) if (Maybe nc = consume_ident_of(s, V::NoClip)) { l.origin = b; l.clip = nc; }
                    any = true;
                    continue;
                }
            }
            if (!l.px) {
                Value x, y;
                size_t p0 = s.save();
                if (bg_position(s, c, x, y)) {
                    l.px = x;
                    l.py = y;
                    any = true;
                    if (consume_slash(s)) {
                        Maybe w = consume_ident_of(s, V::Cover, V::Contain);
                        if (!w) {
                            w = consume_ident_of(s, V::Auto);
                            if (!w) w = consume_length_or_percent(s, c, ValueRange::NonNegative);
                            if (!w) return false;
                            Maybe h = consume_ident_of(s, V::Auto);
                            if (!h) h = consume_length_or_percent(s, c, ValueRange::NonNegative);
                            if (h) w = Value::pair(std::move(*w), std::move(*h), true);
                        }
                        l.size = w;
                    }
                    continue;
                }
                s.restore(p0);
            }
            break;
        }
        if (!any)
            return false;
        layers.push_back(std::move(l));
        if (!consume_comma(s))
            break;
    }
    if (!s.at_end())
        return false;
    auto collect = [&](auto member, Value initial) {
        std::vector<Value> items;
        for (Layer &l : layers) {
            Maybe &m = l.*member;
            items.push_back(m ? *m : initial);
        }
        return Value::list(ValueKind::CommaList, std::move(items));
    };
    add_longhand(out, P::MaskImage, sh, collect(&Layer::image, Value::keyword(V::None)));
    add_longhand(out, P::WebkitMaskPositionX, sh, collect(&Layer::px, Value::numeric(0, Unit::Percentage)));
    add_longhand(out, P::WebkitMaskPositionY, sh, collect(&Layer::py, Value::numeric(0, Unit::Percentage)));
    add_longhand(out, P::MaskSize, sh, collect(&Layer::size, Value::keyword(V::Auto)));
    add_longhand(out, P::MaskRepeat, sh, collect(&Layer::repeat, Value::keyword(V::Repeat)));
    add_longhand(out, P::MaskComposite, sh, collect(&Layer::composite, Value::keyword(V::Add)));
    add_longhand(out, P::MaskMode, sh, collect(&Layer::mode, Value::keyword(V::MatchSource)));
    add_longhand(out, P::MaskOrigin, sh, collect(&Layer::origin, Value::keyword(V::BorderBox)));
    add_longhand(out, P::MaskClip, sh, collect(&Layer::clip, Value::keyword(V::BorderBox)));
    fill_initial(out, sh, first);
    return true;
}


/* transition and animation: comma-separated layers of keyword/time/easing parts */
bool layered(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    bool is_transition = sh == P::Transition;
    struct Layer {
        Maybe name, duration, timing, delay, count, direction, fill, state, behavior;
    };
    std::vector<Layer> layers;
    size_t first = out.size();
    for (;;) {
        Layer l;
        bool any = false;
        while (!s.at_end() && s.peek().type != TokenType::Comma) {
            if (!l.timing) {
                if (Maybe e = consume_easing(s, c)) { l.timing = e; any = true; continue; }
            }
            if (Maybe t = consume_time(s, c, ValueRange::All)) {
                if (!l.duration) {
                    if (t->kind == ValueKind::Numeric && t->number < 0)
                        return false;
                    l.duration = t;
                } else if (!l.delay) {
                    l.delay = t;
                } else {
                    return false;
                }
                any = true;
                continue;
            }
            if (is_transition) {
                if (!l.behavior && (l.behavior = consume_ident_of(s, V::Normal, V::AllowDiscrete))) { any = true; continue; }
                if (!l.name) {
                    if (Maybe k = consume_ident_of(s, V::None, V::All)) { l.name = k; any = true; continue; }
                    if (Maybe k = consume_ident(s)) { l.name = k; any = true; continue; }
                }
            } else {
                if (!l.count) {
                    if (Maybe k = consume_ident_of(s, V::Infinite)) { l.count = k; any = true; continue; }
                    if (Maybe n = consume_number(s, c, ValueRange::NonNegative)) { l.count = n; any = true; continue; }
                }
                if (!l.direction && (l.direction = consume_ident_of(s, V::Normal, V::Reverse, V::Alternate, V::AlternateReverse))) { any = true; continue; }
                if (!l.fill && (l.fill = consume_ident_of(s, V::None, V::Forwards, V::Backwards, V::Both))) { any = true; continue; }
                if (!l.state && (l.state = consume_ident_of(s, V::Running, V::Paused))) { any = true; continue; }
                if (!l.name) {
                    if (Maybe str = consume_string(s)) { l.name = str; any = true; continue; }
                    if (Maybe k = consume_ident(s)) { l.name = k; any = true; continue; }
                }
            }
            break;
        }
        if (!any)
            return false;
        layers.push_back(std::move(l));
        if (!consume_comma(s))
            break;
    }
    if (!s.at_end())
        return false;
    auto col = [&](Maybe Layer::*m, Value initial) {
        std::vector<Value> items;
        for (Layer &l : layers)
            items.push_back((l.*m) ? *(l.*m) : initial);
        return Value::list(ValueKind::CommaList, std::move(items));
    };
    Value zero_s = Value::numeric(0, Unit::S);
    if (is_transition) {
        add_longhand(out, P::TransitionProperty, sh, col(&Layer::name, Value::keyword(V::All)));
        add_longhand(out, P::TransitionDuration, sh, col(&Layer::duration, zero_s));
        add_longhand(out, P::TransitionTimingFunction, sh, col(&Layer::timing, Value::keyword(V::Ease)));
        add_longhand(out, P::TransitionDelay, sh, col(&Layer::delay, zero_s));
        add_longhand(out, P::TransitionBehavior, sh, col(&Layer::behavior, Value::keyword(V::Normal)));
    } else {
        add_longhand(out, P::AnimationName, sh, col(&Layer::name, Value::keyword(V::None)));
        add_longhand(out, P::AnimationDuration, sh, col(&Layer::duration, Value::keyword(V::Auto)));
        add_longhand(out, P::AnimationTimingFunction, sh, col(&Layer::timing, Value::keyword(V::Ease)));
        add_longhand(out, P::AnimationDelay, sh, col(&Layer::delay, zero_s));
        add_longhand(out, P::AnimationIterationCount, sh, col(&Layer::count, Value::numeric(1, Unit::Number)));
        add_longhand(out, P::AnimationDirection, sh, col(&Layer::direction, Value::keyword(V::Normal)));
        add_longhand(out, P::AnimationFillMode, sh, col(&Layer::fill, Value::keyword(V::None)));
        add_longhand(out, P::AnimationPlayState, sh, col(&Layer::state, Value::keyword(V::Running)));
    }
    fill_initial(out, sh, first);
    return true;
}

bool white_space(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    static const struct { V kw, collapse, wrap; } kLegacy[] = {
        { V::Normal, V::Collapse, V::Wrap }, { V::Pre, V::Preserve, V::Nowrap }, { V::Nowrap, V::Collapse, V::Nowrap },
        { V::PreWrap, V::Preserve, V::Wrap }, { V::PreLine, V::PreserveBreaks, V::Wrap },
        { V::BreakSpaces, V::BreakSpaces, V::Wrap },
    };
    size_t at = s.save();
    if (Maybe k = consume_ident_of(s, V::Normal, V::Pre, V::Nowrap, V::PreWrap, V::PreLine, V::BreakSpaces)) {
        if (s.at_end()) {
            for (const auto &l : kLegacy)
                if (l.kw == k->id) {
                    add_longhand(out, P::WhiteSpaceCollapse, sh, Value::keyword(l.collapse));
                    add_longhand(out, P::TextWrapMode, sh, Value::keyword(l.wrap));
                    return true;
                }
        }
        s.restore(at);
    }
    return any_order(sh, s, c, { { P::WhiteSpaceCollapse, { P::WhiteSpaceCollapse } }, { P::TextWrapMode, { P::TextWrapMode } } }, out);
}

/* <grid-line> [ / <grid-line> ]? ... up to n lines onto the longhands in order */
bool grid_lines(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out, size_t n)
{
    std::vector<Value> lines;
    for (;;) {
        Maybe l = consume_grid_line(s, c);
        if (!l)
            return false;
        lines.push_back(std::move(*l));
        if (lines.size() >= n || !consume_slash(s))
            break;
    }
    std::vector<PropertyId> t = longhands_of(sh);
    if (t.size() != n)
        return false;
    /* left out: the opposite side takes a custom ident's, else auto */
    /* an ident that is also a keyword of some other property (a, header...) parses as a Keyword */
    auto is_ident = [](const Value &v) {
        return v.kind == ValueKind::CustomIdent || (v.kind == ValueKind::Keyword && v.id != V::Auto && v.id != V::Span);
    };
    auto fallback = [&]() -> Value {
        const Value &src = lines[0];
        if (is_ident(src))
            return src;
        return Value::keyword(V::Auto);
    };
    if (n == 2) {
        add_longhand(out, t[0], sh, lines[0]);
        add_longhand(out, t[1], sh, lines.size() > 1 ? lines[1] : fallback());
        return true;
    }
    /* grid-area: row-start / column-start / row-end / column-end */
    Value rs = lines[0];
    Value cs = lines.size() > 1 ? lines[1] : (is_ident(rs) ? rs : Value::keyword(V::Auto));
    Value re = lines.size() > 2 ? lines[2] : (is_ident(rs) ? rs : Value::keyword(V::Auto));
    Value ce = lines.size() > 3 ? lines[3] : (is_ident(cs) ? cs : Value::keyword(V::Auto));
    add_longhand(out, t[0], sh, std::move(rs));
    add_longhand(out, t[1], sh, std::move(cs));
    add_longhand(out, t[2], sh, std::move(re));
    add_longhand(out, t[3], sh, std::move(ce));
    return true;
}


/* container: <container-name> [ / <container-type> ]? */
/* font-synthesis: none | [ weight || style || small-caps || position ] (oblique-only counts as style) */
bool font_synthesis_shorthand(PropertyId sh, Stream &s, const Context &, std::vector<Longhand> &out)
{
    bool weight = false, style = false, caps = false, any = false;
    std::vector<std::string> seen;
    for (;;) {
        const Token &t = s.peek();
        if (t.type != TokenType::Ident) break;
        std::string w;
        for (char ch : t.value) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        if (w == "none" && !any) { s.consume_including_ws(); any = true; break; }
        if (w != "weight" && w != "style" && w != "small-caps" && w != "position" && w != "oblique-only") break;
        if (std::find(seen.begin(), seen.end(), w) != seen.end()) return false;
        if ((w == "style" && std::find(seen.begin(), seen.end(), "oblique-only") != seen.end()) ||
            (w == "oblique-only" && std::find(seen.begin(), seen.end(), "style") != seen.end()))
            return false;
        seen.push_back(w);
        if (w == "weight") weight = true;
        else if (w == "style" || w == "oblique-only") style = true;
        else if (w == "small-caps") caps = true;
        any = true;
        s.consume_including_ws();
    }
    if (!any)
        return false;
    auto kw = [](bool on) { return Value::keyword(on ? V::Auto : V::None); };
    add_longhand(out, P::FontSynthesisWeight, sh, kw(weight));
    add_longhand(out, P::FontSynthesisStyle, sh, kw(style));
    add_longhand(out, P::FontSynthesisSmallCaps, sh, kw(caps));
    return true;
}

/* animation-range: [ <start> <end>? ]# */
bool animation_range_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    LocalContext local;
    std::vector<Value> starts, ends;
    for (;;) {
        Maybe a = parse_longhand(P::AnimationRangeStart, s, c, local);
        if (!a)
            return false;
        size_t at = s.save();
        Maybe b = parse_longhand(P::AnimationRangeEnd, s, c, local);
        if (!b) {
            s.restore(at);
            /* a lone named range ends at the same name's 100% */
            const Value *name = a->kind == ValueKind::Keyword && a->id != V::Normal ? &*a
                                : (a->kind == ValueKind::List && !a->items.empty() ? &a->items[0] : nullptr);
            if (name && name->kind == ValueKind::Keyword)
                b = Value::list(ValueKind::List, { Value::keyword(name->id), Value::numeric(100, Unit::Percentage) });
            else
                b = Value::keyword(V::Normal);
        }
        starts.push_back(std::move(*a));
        ends.push_back(std::move(*b));
        if (!consume_comma(s))
            break;
    }
    add_longhand(out, P::AnimationRangeStart, sh, Value::list(ValueKind::CommaList, std::move(starts)));
    add_longhand(out, P::AnimationRangeEnd, sh, Value::list(ValueKind::CommaList, std::move(ends)));
    return true;
}

/* position-try: <'position-try-order'>? <'position-try-fallbacks'> */
bool position_try_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    LocalContext local;
    Maybe order = parse_longhand(P::PositionTryOrder, s, c, local);
    Maybe fb = parse_longhand(P::PositionTryFallbacks, s, c, local);
    if (!fb)
        return false;
    add_longhand(out, P::PositionTryOrder, sh, order ? std::move(*order) : Value::keyword(V::Normal));
    add_longhand(out, P::PositionTryFallbacks, sh, std::move(*fb));
    return true;
}

/* offset: [ <position>? [ <path> [ <distance> || <rotate> ]? ]? ]! [ / <anchor> ]? */
bool offset_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    LocalContext local;
    Maybe pos = parse_longhand(P::OffsetPosition, s, c, local);
    Maybe path = parse_longhand(P::OffsetPath, s, c, local);
    Maybe dist, rot;
    if (path) {
        for (int i = 0; i < 2; i++) {
            if (!dist && (dist = parse_longhand(P::OffsetDistance, s, c, local))) continue;
            if (!rot && (rot = parse_longhand(P::OffsetRotate, s, c, local))) continue;
            break;
        }
    }
    if (!pos && !path)
        return false;
    Maybe anchor;
    if (consume_slash(s)) {
        anchor = parse_longhand(P::OffsetAnchor, s, c, local);
        if (!anchor)
            return false;
    }
    add_longhand(out, P::OffsetPosition, sh, pos ? std::move(*pos) : Value::keyword(V::Normal));
    add_longhand(out, P::OffsetPath, sh, path ? std::move(*path) : Value::keyword(V::None));
    add_longhand(out, P::OffsetDistance, sh, dist ? std::move(*dist) : Value::numeric(0, Unit::Px));
    add_longhand(out, P::OffsetRotate, sh, rot ? std::move(*rot) : Value::keyword(V::Auto));
    add_longhand(out, P::OffsetAnchor, sh, anchor ? std::move(*anchor) : Value::keyword(V::Auto));
    return true;
}

/* columns: [ <column-width> || <column-count> ] [ / <column-height> ]?: `auto` may stand for either */
bool columns_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    LocalContext local;
    Maybe width, count;
    int autos = 0;
    for (int i = 0; i < 2 && !s.at_end(); i++) {
        if (Maybe a = consume_ident_of(s, V::Auto)) { autos++; continue; }
        if (!width && (width = consume_length(s, c, ValueRange::NonNegative))) continue;
        if (!count && (count = consume_integer(s, c, 1))) continue;
        break;
    }
    int given = (width ? 1 : 0) + (count ? 1 : 0) + autos;
    if (given == 0 || given > 2 || autos > 2 || (width && count && autos))
        return false;
    if (!width) width = Value::keyword(V::Auto);
    if (!count) count = Value::keyword(V::Auto);
    Maybe height;
    if (consume_slash(s)) {
        height = parse_longhand(P::ColumnHeight, s, c, local);
        if (!height)
            return false;
    }
    add_longhand(out, P::ColumnWidth, sh, std::move(*width));
    add_longhand(out, P::ColumnCount, sh, std::move(*count));
    add_longhand(out, P::ColumnHeight, sh, height ? std::move(*height) : Value::keyword(V::Auto));
    add_longhand(out, P::ColumnWrap, sh, Value::keyword(V::Auto));
    return true;
}

bool container_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    LocalContext local;
    Maybe name = parse_longhand(P::ContainerName, s, c, local);
    if (!name)
        return false;
    Maybe type;
    if (consume_slash(s)) {
        type = parse_longhand(P::ContainerType, s, c, local);
        if (!type)
            return false;
    }
    add_longhand(out, P::ContainerName, sh, std::move(*name));
    add_longhand(out, P::ContainerType, sh, type ? std::move(*type) : Value::keyword(V::Normal));
    return true;
}

/* font-variant: normal | none | any of the longhands' words, in any order */
bool font_variant_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    static const PropertyId props[] = { P::FontVariantLigatures, P::FontVariantCaps, P::FontVariantAlternates,
                                        P::FontVariantNumeric, P::FontVariantEastAsian, P::FontVariantPosition,
                                        P::FontVariantEmoji };
    LocalContext local;
    std::vector<Maybe> got(std::size(props));
    if (s.peek().type == TokenType::Ident) {
        std::string w;
        for (char ch : s.peek().value) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        if (w == "normal" || w == "none") {
            s.consume_including_ws();
            for (size_t i = 0; i < std::size(props); i++)
                add_longhand(out, props[i], sh, Value::keyword(i == 0 && w == "none" ? V::None : V::Normal));
            return true;
        }
    }
    bool any = false;
    std::vector<std::vector<Value>> words(std::size(props));
    while (!s.at_end()) {
        bool progressed = false;
        for (size_t i = 0; i < std::size(props) && !progressed; i++) {
            size_t at = s.save();
            /* one word at a time: parse the property's grammar, and take its words */
            Maybe v = parse_longhand(props[i], s, c, local);
            if (!v) { s.restore(at); continue; }
            if (v->kind == ValueKind::Keyword && (v->id == V::Normal || v->id == V::None)) { s.restore(at); continue; }
            if (got[i]) { s.restore(at); continue; }
            got[i] = std::move(v);
            progressed = any = true;
        }
        if (!progressed)
            break;
    }
    if (!any)
        return false;
    for (size_t i = 0; i < std::size(props); i++)
        add_longhand(out, props[i], sh, got[i] ? std::move(*got[i]) : Value::keyword(V::Normal));
    return true;
}

/* grid-template: none | [ <line-names>? <string> <track-size>? <line-names>? ]+ [ / <track-list> ]? | <track-list> / <track-list> */
bool grid_template_parts(Stream &s, const Context &c, Maybe &rows, Maybe &cols, Maybe &areas)
{
    LocalContext local;
    if (Maybe k = consume_ident_of(s, V::None)) {
        rows = k; cols = k; areas = k;
        return true;
    }
    /* the string form starts with a string, or a line-names block then a string */
    size_t at = s.save();
    bool strings = s.peek().type == TokenType::String;
    if (!strings && s.peek().type == TokenType::LeftBracket) {
        Stream probe = s;
        probe.block();
        probe.consume_ws();
        strings = probe.peek().type == TokenType::String;
    }
    s.restore(at);
    if (!strings) {
        rows = parse_longhand(P::GridTemplateRows, s, c, local);
        if (!rows || !consume_slash(s))
            return false;
        cols = parse_longhand(P::GridTemplateColumns, s, c, local);
        areas = Value::keyword(V::None);
        return cols.has_value();
    }
    std::vector<Value> row_items, area_rows;
    for (;;) {
        std::vector<Value> before;
        size_t p0 = s.save();
        Maybe names = consume_line_names(s);
        Maybe str = consume_string(s);
        if (!str) { s.restore(p0); break; }
        if (names) row_items.push_back(std::move(*names));
        area_rows.push_back(std::move(*str));
        Maybe size = consume_track_size(s, c);
        row_items.push_back(size ? std::move(*size) : Value::keyword(V::Auto));
        if (Maybe after = consume_line_names(s)) row_items.push_back(std::move(*after));
    }
    if (area_rows.empty())
        return false;
    rows = Value::list(ValueKind::List, std::move(row_items));
    areas = Value::list(ValueKind::List, std::move(area_rows));
    if (consume_slash(s)) {
        cols = parse_longhand(P::GridTemplateColumns, s, c, local);
        if (!cols)
            return false;
    } else {
        cols = Value::keyword(V::None);
    }
    return true;
}

bool grid_template_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    Maybe rows, cols, areas;
    if (!grid_template_parts(s, c, rows, cols, areas))
        return false;
    add_longhand(out, P::GridTemplateRows, sh, std::move(*rows));
    add_longhand(out, P::GridTemplateColumns, sh, std::move(*cols));
    add_longhand(out, P::GridTemplateAreas, sh, std::move(*areas));
    return true;
}

/* grid: <grid-template> | <rows> / auto-flow && dense? <auto-columns>? | auto-flow && dense? <auto-rows>? / <cols> */
bool grid_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    LocalContext local;
    auto auto_flow = [&](bool column, Maybe &flow) -> bool {
        bool af = false, dense = false;
        for (int i = 0; i < 2; i++) {
            std::string w;
            if (s.peek().type == TokenType::Ident)
                for (char ch : s.peek().value) w.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
            if (w == "auto-flow" && !af) { af = true; s.consume_including_ws(); continue; }
            if (w == "dense" && !dense) { dense = true; s.consume_including_ws(); continue; }
            break;
        }
        if (!af) return false;
        Value axis = Value::keyword(column ? V::Column : V::Row);
        flow = dense ? Value::list(ValueKind::List, { std::move(axis), Value::keyword(V::Dense) }) : std::move(axis);
        return true;
    };
    size_t at = s.save();
    Maybe flow;
    /* auto-flow rows / explicit columns */
    if (auto_flow(false, flow)) {
        Maybe auto_rows = s.peek().type == TokenType::Delimiter ? std::nullopt : parse_longhand(P::GridAutoRows, s, c, local);
        if (!consume_slash(s))
            return false;
        Maybe cols = parse_longhand(P::GridTemplateColumns, s, c, local);
        if (!cols)
            return false;
        add_longhand(out, P::GridAutoFlow, sh, std::move(*flow));
        add_longhand(out, P::GridAutoRows, sh, auto_rows ? std::move(*auto_rows) : Value::keyword(V::Auto));
        add_longhand(out, P::GridTemplateColumns, sh, std::move(*cols));
        add_longhand(out, P::GridTemplateRows, sh, Value::keyword(V::None));
        add_longhand(out, P::GridTemplateAreas, sh, Value::keyword(V::None));
        add_longhand(out, P::GridAutoColumns, sh, Value::keyword(V::Auto));
        return true;
    }
    s.restore(at);
    /* explicit rows / auto-flow columns */
    {
        Maybe rows = parse_longhand(P::GridTemplateRows, s, c, local);
        if (rows && consume_slash(s) && auto_flow(true, flow)) {
            Maybe auto_cols = s.at_end() ? std::nullopt : parse_longhand(P::GridAutoColumns, s, c, local);
            add_longhand(out, P::GridAutoFlow, sh, std::move(*flow));
            add_longhand(out, P::GridAutoColumns, sh, auto_cols ? std::move(*auto_cols) : Value::keyword(V::Auto));
            add_longhand(out, P::GridTemplateRows, sh, std::move(*rows));
            add_longhand(out, P::GridTemplateColumns, sh, Value::keyword(V::None));
            add_longhand(out, P::GridTemplateAreas, sh, Value::keyword(V::None));
            add_longhand(out, P::GridAutoRows, sh, Value::keyword(V::Auto));
            return true;
        }
    }
    s.restore(at);
    Maybe rows, cols, areas;
    if (!grid_template_parts(s, c, rows, cols, areas))
        return false;
    add_longhand(out, P::GridTemplateRows, sh, std::move(*rows));
    add_longhand(out, P::GridTemplateColumns, sh, std::move(*cols));
    add_longhand(out, P::GridTemplateAreas, sh, std::move(*areas));
    add_longhand(out, P::GridAutoFlow, sh, Value::keyword(V::Row));
    add_longhand(out, P::GridAutoRows, sh, Value::keyword(V::Auto));
    add_longhand(out, P::GridAutoColumns, sh, Value::keyword(V::Auto));
    return true;
}

bool background_position(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    std::vector<Value> xs, ys;
    for (;;) {
        Value x, y;
        if (!bg_position(s, c, x, y))
            return false;
        xs.push_back(std::move(x));
        ys.push_back(std::move(y));
        if (!consume_comma(s))
            break;
    }
    add_longhand(out, P::BackgroundPositionX, sh, Value::list(ValueKind::CommaList, std::move(xs)));
    add_longhand(out, P::BackgroundPositionY, sh, Value::list(ValueKind::CommaList, std::move(ys)));
    return true;
}

bool mask_position(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    std::vector<Value> xs, ys;
    for (;;) {
        Value x, y;
        if (!bg_position(s, c, x, y))
            return false;
        xs.push_back(std::move(x));
        ys.push_back(std::move(y));
        if (!consume_comma(s))
            break;
    }
    add_longhand(out, P::WebkitMaskPositionX, sh, Value::list(ValueKind::CommaList, std::move(xs)));
    add_longhand(out, P::WebkitMaskPositionY, sh, Value::list(ValueKind::CommaList, std::move(ys)));
    return true;
}



/* border-image: <source> || <slice> [ / <width>? [ / <outset> ]? ]? || <repeat> */
bool border_image(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out)
{
    LocalContext local;
    Maybe source, slice, width, outset, repeat;
    while (!s.at_end()) {
        size_t at = s.save();
        if (!source && (source = parse_longhand(P::BorderImageSource, s, c, local))) continue;
        s.restore(at);
        if (!repeat && (repeat = parse_longhand(P::BorderImageRepeat, s, c, local))) continue;
        s.restore(at);
        if (!slice && (slice = parse_longhand(P::BorderImageSlice, s, c, local))) {
            if (consume_slash(s)) {
                width = parse_longhand(P::BorderImageWidth, s, c, local);
                if (consume_slash(s)) {
                    outset = parse_longhand(P::BorderImageOutset, s, c, local);
                    if (!outset) return false;
                } else if (!width) {
                    return false;
                }
            }
            continue;
        }
        s.restore(at);
        return false;
    }
    if (!source && !slice && !repeat)
        return false;
    add_longhand(out, P::BorderImageSource, sh, source ? std::move(*source) : Value::keyword(V::None));
    add_longhand(out, P::BorderImageSlice, sh, slice ? std::move(*slice) : Value::numeric(100, Unit::Percentage));
    add_longhand(out, P::BorderImageWidth, sh, width ? std::move(*width) : Value::numeric(1, Unit::Number));
    add_longhand(out, P::BorderImageOutset, sh, outset ? std::move(*outset) : Value::numeric(0, Unit::Number));
    add_longhand(out, P::BorderImageRepeat, sh, repeat ? std::move(*repeat) : Value::keyword(V::Stretch));
    return true;
}

} // namespace

namespace {

bool is_wide(V id) { return id == V::Initial || id == V::Inherit || id == V::Unset || id == V::Revert || id == V::RevertLayer; }

bool has_var(const Token *t, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (t[i].type == TokenType::Function && (t[i].id == V::Var || (t[i].value.size() > 2 && t[i].value[0] == '-' && t[i].value[1] == '-')))
            return true; /* var() or a custom function: both substituted at computed-value time */
    return false;
}

std::string text_of(const Token *t, size_t n)
{
    size_t b = 0, e = n;
    while (b < e && t[b].type == TokenType::Whitespace)
        b++;
    while (e > b && t[e - 1].type == TokenType::Whitespace)
        e--;
    std::string out;
    for (size_t i = b; i < e; i++)
        t[i].serialize(out);
    return out;
}

/* the shorthand's own grammar; false: invalid (or not ours) */
bool parse_shorthand(PropertyId sh, Stream &s, const Context &c, std::vector<Longhand> &out, bool &known)
{
    known = true;
    bool ported = true;
    if (spec_only_shorthand(sh, s, c, out, ported))
        return true;
    if (ported)
        return false; /* it was theirs, and invalid */
    ported = true;
    switch (sh) {
    case P::Margin: case P::Padding: case P::Inset: case P::ScrollMargin: case P::ScrollPadding:
    case P::BorderWidth: case P::BorderStyle: case P::BorderColor:
        return four_sides(sh, s, c, out);
    case P::MarginBlock: case P::MarginInline: case P::PaddingBlock: case P::PaddingInline: case P::InsetBlock:
    case P::InsetInline: case P::ScrollMarginBlock: case P::ScrollMarginInline: case P::ScrollPaddingBlock:
    case P::ScrollPaddingInline: case P::BorderBlockWidth: case P::BorderInlineWidth: case P::BorderBlockStyle:
    case P::BorderInlineStyle: case P::BorderBlockColor: case P::BorderInlineColor: case P::Gap: case P::Overflow:
    case P::OverscrollBehavior: case P::PlaceContent: case P::PlaceItems: case P::PlaceSelf: case P::BorderSpacing:
        return two_values(sh, s, c, out);
    case P::BorderRadius: return border_radius(sh, s, c, out);
    case P::Border: return border_all(sh, s, c, out, with_suffix(sh, "-width"), with_suffix(sh, "-style"), with_suffix(sh, "-color"));
    case P::BorderTop: case P::BorderRight: case P::BorderBottom: case P::BorderLeft: case P::BorderBlockStart:
    case P::BorderBlockEnd: case P::BorderInlineStart: case P::BorderInlineEnd: case P::BorderBlock:
    case P::BorderInline: case P::Outline: case P::ColumnRule:
        return border_all(sh, s, c, out, with_suffix(sh, "-width"), with_suffix(sh, "-style"), with_suffix(sh, "-color"));
    case P::Flex: return flex(sh, s, c, out);
    case P::FlexFlow: return any_order(sh, s, c, { { P::FlexDirection, { P::FlexDirection } }, { P::FlexWrap, { P::FlexWrap } } }, out);
    case P::Font: return font(sh, s, c, out);
    case P::Background: return background(sh, s, c, out);
    case P::Transition: case P::Animation: return layered(sh, s, c, out);
    case P::WhiteSpace: return white_space(sh, s, c, out);
    case P::TextWrap: return any_order(sh, s, c, { { P::TextWrapMode, { P::TextWrapMode } }, { P::TextWrapStyle, { P::TextWrapStyle } } }, out);
    case P::GridRow: case P::GridColumn: return grid_lines(sh, s, c, out, 2);
    case P::GridTemplate: return grid_template_shorthand(sh, s, c, out);
    case P::Grid: return grid_shorthand(sh, s, c, out);
    case P::Container: return container_shorthand(sh, s, c, out);
    case P::FontSynthesis: return font_synthesis_shorthand(sh, s, c, out);
    case P::FontVariant: return font_variant_shorthand(sh, s, c, out);
    case P::Columns: return columns_shorthand(sh, s, c, out);
    case P::AnimationRange: return animation_range_shorthand(sh, s, c, out);
    case P::PositionTry: return position_try_shorthand(sh, s, c, out);
    case P::Offset: return offset_shorthand(sh, s, c, out);
    case P::ContainIntrinsicSize: return two_values(sh, s, c, out);
    case P::WebkitTextStroke:
        return any_order(sh, s, c, { { P::WebkitTextStrokeWidth, { P::WebkitTextStrokeWidth } }, { P::WebkitTextStrokeColor, { P::WebkitTextStrokeColor } } }, out);
    case P::GridArea: return grid_lines(sh, s, c, out, 4);
    case P::BackgroundPosition: return background_position(sh, s, c, out);
    case P::MaskPosition: return mask_position(sh, s, c, out);
    case P::BorderImage: return border_image(sh, s, c, out);
    case P::Mask: return mask(sh, s, c, out);
    case P::TextDecoration:
        return any_order(sh, s, c, { { P::TextDecorationLine, { P::TextDecorationLine } },
                                     { P::TextDecorationStyle, { P::TextDecorationStyle } },
                                     { P::TextDecorationColor, { P::TextDecorationColor } },
                                     { P::TextDecorationThickness, { P::TextDecorationThickness } } }, out);
    case P::ListStyle:
        return any_order(sh, s, c, { { P::ListStyleType, { P::ListStyleType } }, { P::ListStylePosition, { P::ListStylePosition } },
                                     { P::ListStyleImage, { P::ListStyleImage } } }, out);
    default: known = false; return false;
    }
}

} // namespace

bool shorthand_supported(PropertyId id)
{
    static const PropertyId kList[] = {
        P::Margin, P::Padding, P::Inset, P::ScrollMargin, P::ScrollPadding, P::BorderWidth, P::BorderStyle,
        P::BorderColor, P::MarginBlock, P::MarginInline, P::PaddingBlock, P::PaddingInline, P::InsetBlock,
        P::InsetInline, P::ScrollMarginBlock, P::ScrollMarginInline, P::ScrollPaddingBlock, P::ScrollPaddingInline,
        P::BorderBlockWidth, P::BorderInlineWidth, P::BorderBlockStyle, P::BorderInlineStyle, P::BorderBlockColor,
        P::BorderInlineColor, P::Gap, P::Overflow, P::OverscrollBehavior, P::PlaceContent, P::PlaceItems,
        P::PlaceSelf, P::BorderSpacing, P::BorderRadius, P::Border, P::BorderTop, P::BorderRight, P::BorderBottom,
        P::BorderLeft, P::BorderBlockStart, P::BorderBlockEnd, P::BorderInlineStart, P::BorderInlineEnd,
        P::BorderBlock, P::BorderInline, P::Outline, P::ColumnRule, P::Flex, P::FlexFlow, P::Font, P::Background,
        P::Transition, P::Animation, P::TextDecoration, P::ListStyle, P::BorderClip, P::BorderTopRadius,
        P::BorderRightRadius, P::BorderBottomRadius, P::BorderLeftRadius, P::MinSize, P::MaxSize, P::TextSpacing, P::LineClamp, P::BlockStep,
        P::WhiteSpace, P::TextWrap, P::GridTemplate, P::Grid, P::Container, P::FontVariant, P::Columns,
        P::ContainIntrinsicSize, P::FontSynthesis, P::AnimationRange, P::PositionTry, P::Offset, P::WebkitTextStroke, P::All, P::GridRow, P::GridColumn, P::GridArea, P::BackgroundPosition, P::MaskPosition, P::Mask, P::BorderImage,
    };
    if (std::find(std::begin(kList), std::end(kList), id) != std::end(kList))
        return true;
    bool ported = true;
    Stream probe;
    Context ctx;
    std::vector<Longhand> scratch;
    spec_only_shorthand(id, probe, ctx, scratch, ported);
    return ported;
}

bool parse_declaration(PropertyId id, const Token *value, size_t count, const Context &ctx, std::vector<Longhand> &out)
{
    const PropertyInfo &info = property_info(id);
    if (info.id == PropertyId::Invalid)
        return false;
    Stream s(value, count);
    s.consume_ws();
    size_t first = out.size();

    auto targets = [&]() {
        std::vector<PropertyId> t;
        if (info.is_shorthand)
            t.assign(info.longhands, info.longhands + info.n_longhands);
        else
            t.push_back(id);
        return t;
    };

    /* a CSS-wide keyword alone */
    if (s.peek().type == TokenType::Ident) {
        V k = s.peek_id();
        if (is_wide(k)) {
            size_t at = s.save();
            s.consume_including_ws();
            if (s.at_end()) {
                for (PropertyId t : targets())
                    add_longhand(out, t, info.is_shorthand ? id : PropertyId::Invalid, Value::wide(k));
                return true;
            }
            s.restore(at);
        }
    }

    /* var(): can't be checked until it's substituted */
    if (has_var(value, count)) {
        std::string text = text_of(value, count);
        for (PropertyId t : targets()) {
            Value v;
            if (info.is_shorthand) {
                v.kind = ValueKind::Pending;
                v.number = static_cast<double>(static_cast<int>(id)); /* the shorthand, to reparse after substitution */
                v.text = text;
            } else {
                v.kind = ValueKind::Unparsed;
                v.text = text;
            }
            add_longhand(out, t, info.is_shorthand ? id : PropertyId::Invalid, std::move(v));
        }
        return true;
    }

    if (info.is_shorthand) {
        bool known = true;
        if (!parse_shorthand(id, s, ctx, out, known) || !s.at_end()) {
            out.resize(first);
            return false;
        }
        return true;
    }
    LocalContext local;
    Maybe v = parse_longhand(id, s, ctx, local);
    if (!v || !s.at_end())
        return false;
    add_longhand(out, id, PropertyId::Invalid, std::move(*v));
    return true;
}

bool check_declaration(void *ctx, PropertyId id, const Token *value, size_t count)
{
    Context c;
    if (ctx)
        c = *static_cast<const Context *>(ctx);
    std::vector<Longhand> scratch;
    return parse_declaration(id, value, count, c, scratch);
}

} // namespace veyra::css

/* The parsed value of a property: one tagged tree for every kind of CSS value.
 * Rebuilt from the recovered middle of the original value.h (the ValueKind comments are
 * the original's) and from how math.cc, colors.cc and compute_value.cc use it. */
#pragma once

#include "keywords.gen.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace veyra::css {

enum class Unit : uint8_t {
    Number, Integer, Percentage,
    /* absolute lengths */
    Px, Cm, Mm, Q, In, Pt, Pc,
    /* font-relative */
    Em, QuirkyEm, Rem, Ex, Rex, Ch, Rch, Cap, Rcap, Ic, Ric, Lh, Rlh,
    /* viewport-relative: default, small, large, dynamic */
    Vw, Vh, Vi, Vb, Vmin, Vmax,
    Svw, Svh, Svi, Svb, Svmin, Svmax,
    Lvw, Lvh, Lvi, Lvb, Lvmin, Lvmax,
    Dvw, Dvh, Dvi, Dvb, Dvmin, Dvmax,
    /* container-relative */
    Cqw, Cqh, Cqi, Cqb, Cqmin, Cqmax,
    UserUnits, /* SVG's unitless length */
    Deg, Grad, Rad, Turn,
    S, Ms,
    Hz, Khz,
    Dppx, X, Dpi, Dpcm,
    Fr,
    Unknown,
};

enum class Category : uint8_t { Number, Percent, Length, Angle, Time, Frequency, Resolution, Flex, Other };

Unit unit_by_name(std::string_view name); /* a dimension's unit, case-insensitive; Unknown if none */
std::string_view unit_name(Unit unit);    /* lowercase, as serialized */
Category unit_category(Unit unit);

enum class ValueKind : uint8_t {
    Keyword,     /* id */
    Wide,        /* a CSS-wide keyword: initial, inherit, unset, revert, revert-layer (id) */
    Numeric,     /* number, unit */
    Math,        /* a math function: id is its name (calc, min...), items its arguments' trees */
    MathOp,      /* inside Math: '+', '-', '*', '/' in number (as a char), items the operands */
    Color,       /* color.cc: a hex or named color (rgba), or id the space and items the channels and alpha */
    RelativeColor, /* color.cc: rgb(from red r g b), alpha(from red / 0.5) */
    ColorMix,      /* color.cc: color-mix() */
    String,      /* text */
    Url,         /* text */
    CustomIdent, /* text (dashed idents too) */
    FamilyName,  /* a font family's name (text), quoted when it must be */
    Function,    /* id (or text when it isn't a keyword), items the arguments */
    Gradient,    /* images.cc: id the function, items its parts then its color stops */
    Shape,       /* shapes.cc: a basic shape, path() or ray() */
    LineNames,   /* grid.cc: grid line names, items custom idents: [a b] */
    List,        /* items, space-separated */
    CommaList,   /* items, comma-separated */
    SlashList,   /* items, separated by " / " */
    Pair,        /* two items; serialized as one when they're equal, unless keep_pair */
    Unparsed,    /* a custom property's value, or one with var(): text is the source */
    Pending,     /* a shorthand's longhand waiting for var() substitution: id unused */
    PendingSystemFont, /* a font longhand set by a system font (font: caption), until it's
                          resolved: id is the font (Blink's CSSPendingSystemFontValue) */
};

struct Value {
    ValueKind kind = ValueKind::Keyword;
    ValueId id = ValueId::Invalid;
    Unit unit = Unit::Number;
    bool keep_pair = false;
    bool implicit = false; /* Wide: the initial a shorthand gave a longhand it left out (not compared) */
    uint8_t range = 0;     /* Math: the ValueRange its context allows, clamped to when computed (not compared) */
    double number = 0;
    uint32_t rgba = 0; /* 0xRRGGBBAA */
    std::string text;
    std::vector<Value> items;

    static Value keyword(ValueId id);
    static Value wide(ValueId id);
    static Value implicit_initial(); /* wide(Initial) for a longhand a shorthand left out */
    static Value numeric(double number, Unit unit);
    static Value string(std::string_view s);
    static Value url(std::string_view s);
    static Value custom_ident(std::string_view s);
    static Value list(ValueKind kind, std::vector<Value> items);
    static Value pair(Value a, Value b, bool keep = false);
    static Value color(uint32_t rgba);

    bool is(ValueId keyword) const { return kind == ValueKind::Keyword && id == keyword; }
    bool is_numeric() const { return kind == ValueKind::Numeric; }
    bool is_math() const { return kind == ValueKind::Math; }
    bool operator==(const Value &other) const;
};

/* A number as CSSOM writes it: at most six significant digits, no trailing zeros */
void serialize_number(double n, std::string &out);
void serialize(const Value &value, std::string &out);
std::string serialize(const Value &value);

/* math.cc: a parsed math function as text (calc(...) around a simplified tree) */
void serialize_math(const Value &v, std::string &out);

} // namespace veyra::css

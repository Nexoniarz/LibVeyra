/* The CSS parser: rules, at-rules, nesting, declarations (CSS Syntax 3,
 * CSS Nesting 1, the at-rules Chrome ships).
 *
 * Ported from Chromium's Blink, third_party/blink/renderer/core/css/parser/
 * css_parser_impl.{h,cc} at 281b1cd8e528 (branch 8078): ConsumeRuleList,
 * ConsumeAtRuleContents, ConsumeQualifiedRule, ConsumeStyleRule,
 * ConsumeBlockContents, ConsumeNestedRule, ConsumeDeclaration,
 * EmitDeclarationsRuleIfNeeded, the per-at-rule Consume* functions and the
 * allowed-rule sets. Copyright 2014 The Chromium Authors. BSD-3-Clause: see
 * engine/css/LICENSE.chromium.
 *
 * Differences from Blink: the sheet is tokenized once into a vector and
 * blocks are found by their precomputed closing token (Blink's older
 * CSSParserTokenRange way, not its streaming one). Preludes and values are
 * kept as token ranges for the selector, query and value parsers; until a
 * ParseOptions::check is given, a declaration is valid when its value has
 * the general shape every property needs. At-rules Chrome 156 doesn't ship
 * (@mixin, @custom-media, @location, @navigation) are unknown at-rules here. */
#include "rule.h"

#include "../values/strings.h"

#include <cstdint>
#include <utility>

namespace veyra::css {

namespace {

enum class AtRule : uint8_t {
    Invalid,
    Charset,
    Import,
    Namespace,
    Media,
    Supports,
    Container,
    Layer,
    Scope,
    StartingStyle,
    FontFace,
    FontFeatureValues,
    Stylistic,
    Styleset,
    CharacterVariant,
    Swash,
    Ornaments,
    Annotation,
    FontPaletteValues,
    Keyframes,
    WebkitKeyframes,
    Page,
    PageMargin,
    Property,
    CounterStyle,
    PositionTry,
    ViewTransition,
    Function,
};

AtRule at_rule_id(std::string_view name)
{
    static const struct {
        const char *name;
        AtRule id;
    } kNames[] = {
        { "charset", AtRule::Charset },
        { "import", AtRule::Import },
        { "namespace", AtRule::Namespace },
        { "media", AtRule::Media },
        { "supports", AtRule::Supports },
        { "container", AtRule::Container },
        { "layer", AtRule::Layer },
        { "scope", AtRule::Scope },
        { "starting-style", AtRule::StartingStyle },
        { "font-face", AtRule::FontFace },
        { "font-feature-values", AtRule::FontFeatureValues },
        { "stylistic", AtRule::Stylistic },
        { "styleset", AtRule::Styleset },
        { "character-variant", AtRule::CharacterVariant },
        { "swash", AtRule::Swash },
        { "ornaments", AtRule::Ornaments },
        { "annotation", AtRule::Annotation },
        { "font-palette-values", AtRule::FontPaletteValues },
        { "keyframes", AtRule::Keyframes },
        { "-webkit-keyframes", AtRule::WebkitKeyframes },
        { "page", AtRule::Page },
        { "top-left-corner", AtRule::PageMargin },
        { "top-left", AtRule::PageMargin },
        { "top-center", AtRule::PageMargin },
        { "top-right", AtRule::PageMargin },
        { "top-right-corner", AtRule::PageMargin },
        { "bottom-left-corner", AtRule::PageMargin },
        { "bottom-left", AtRule::PageMargin },
        { "bottom-center", AtRule::PageMargin },
        { "bottom-right", AtRule::PageMargin },
        { "bottom-right-corner", AtRule::PageMargin },
        { "left-top", AtRule::PageMargin },
        { "left-middle", AtRule::PageMargin },
        { "left-bottom", AtRule::PageMargin },
        { "right-top", AtRule::PageMargin },
        { "right-middle", AtRule::PageMargin },
        { "right-bottom", AtRule::PageMargin },
        { "property", AtRule::Property },
        { "counter-style", AtRule::CounterStyle },
        { "position-try", AtRule::PositionTry },
        { "view-transition", AtRule::ViewTransition },
        { "function", AtRule::Function },
    };
    for (const auto &n : kNames)
        if (equal_ignoring_ascii_case(name, n.name))
            return n.id;
    return AtRule::Invalid;
}

/* Which rules may appear where (Blink's AllowedRules): one bit per at-rule,
   and two for the qualified rules (style rules, keyframes). */
using Allowed = uint64_t;
constexpr Allowed bit(AtRule a) { return Allowed{ 1 } << static_cast<int>(a); }
constexpr Allowed kQualifiedStyle = Allowed{ 1 } << 62;
constexpr Allowed kQualifiedKeyframe = Allowed{ 1 } << 63;

constexpr Allowed kRegularRules = kQualifiedStyle | bit(AtRule::ViewTransition) | bit(AtRule::FontFace) |
                                  bit(AtRule::FontPaletteValues) | bit(AtRule::Keyframes) | bit(AtRule::Layer) |
                                  bit(AtRule::Media) | bit(AtRule::Page) | bit(AtRule::PositionTry) |
                                  bit(AtRule::Property) | bit(AtRule::Container) | bit(AtRule::CounterStyle) |
                                  bit(AtRule::Scope) | bit(AtRule::StartingStyle) | bit(AtRule::Supports) |
                                  bit(AtRule::WebkitKeyframes) | bit(AtRule::FontFeatureValues) |
                                  bit(AtRule::Function);
constexpr Allowed kTopLevelRules = kRegularRules | bit(AtRule::Charset) | bit(AtRule::Import) | bit(AtRule::Namespace);
constexpr Allowed kKeyframeRules = kQualifiedKeyframe;
constexpr Allowed kFontFeatureRules = bit(AtRule::Annotation) | bit(AtRule::CharacterVariant) |
                                      bit(AtRule::Ornaments) | bit(AtRule::Stylistic) | bit(AtRule::Styleset) |
                                      bit(AtRule::Swash);
constexpr Allowed kPageMarginRules = bit(AtRule::PageMargin);
constexpr Allowed kConditionalRules = bit(AtRule::Media) | bit(AtRule::Supports) | bit(AtRule::Container);
constexpr Allowed kNestedGroupRules = kConditionalRules | bit(AtRule::Layer) | bit(AtRule::Scope) |
                                      bit(AtRule::StartingStyle) | bit(AtRule::ViewTransition);

/* What a block holds (Blink's StyleRule::RuleType for ConsumeBlockContents) */
enum class Block : uint8_t {
    Style,
    Scope,
    Keyframe,
    Page,
    PositionTry,
    Descriptors,       /* @font-face, @property, @counter-style, @font-palette-values, @view-transition... */
    FontFeatureValues, /* descriptors, and @stylistic etc. */
    Function,
};

constexpr size_t kNone = SIZE_MAX;

bool css_wide_keyword(std::string_view s)
{
    for (const char *k : { "initial", "inherit", "unset", "revert", "revert-layer", "default" })
        if (equal_ignoring_ascii_case(s, k))
            return true;
    return false;
}

bool dashed(std::string_view s) { return s.size() > 2 && s[0] == '-' && s[1] == '-'; }

} // namespace

class Parser {
  public:
    Parser(StyleSheet &sheet, const ParseOptions &options) : s_(sheet), o_(options) {}

    void tokenize(std::string source);
    void parse_sheet();
    void parse_declarations(std::vector<Declaration> &out);

  private:
    using Rules = std::vector<std::unique_ptr<Rule>>;

    /* --- tokens --- */
    TokenType type(size_t i, size_t end) const { return i < end ? t()[i].type : TokenType::End; }
    const std::vector<Token> &t() const { return s_.tokens_; }
    size_t skip_ws(size_t i, size_t end) const
    {
        while (i < end && t()[i].type == TokenType::Whitespace)
            i++;
        return i;
    }
    /* past one component value: a whole block when i opens one */
    size_t next(size_t i) const
    {
        if (t()[i].block == BlockType::Start)
            return s_.match_[i] < t().size() ? s_.match_[i] + 1 : t().size();
        return i + 1;
    }
    template <typename... T> size_t skip_until(size_t i, size_t end, T... types) const
    {
        while (i < end && ((t()[i].type != types) && ...))
            i = next(i);
        return i;
    }
    /* the inside of the block opening at i */
    size_t block_close(size_t i) const { return s_.match_[i] < t().size() ? s_.match_[i] : t().size(); }
    Range trimmed(size_t b, size_t e) const
    {
        b = skip_ws(b, e);
        while (e > b && t()[e - 1].type == TokenType::Whitespace)
            e--;
        return { static_cast<uint32_t>(b), static_cast<uint32_t>(e) };
    }

    /* --- rules --- */
    void consume_rule_list(size_t &i, size_t end, Allowed allowed, bool top_level, Nesting nesting, Rule *parent,
                           Rules &out);
    std::unique_ptr<Rule> consume_at_rule(size_t &i, size_t end, Allowed allowed, Nesting nesting, Rule *parent);
    std::unique_ptr<Rule> consume_at_rule_contents(AtRule id, std::string_view name, size_t &i, size_t end,
                                                   Allowed allowed, Nesting nesting, Rule *parent);
    std::unique_ptr<Rule> consume_qualified_rule(size_t &i, size_t end, Allowed allowed, Nesting nesting,
                                                 Rule *parent);
    std::unique_ptr<Rule> consume_style_rule(size_t &i, size_t end, Nesting nesting, Rule *parent, bool nested,
                                             bool &invalid_rule);
    std::unique_ptr<Rule> consume_keyframe_rule(size_t &i, size_t end);
    std::unique_ptr<Rule> consume_nested_rule(const AtRule *id, std::string_view name, Block block, size_t &i,
                                              size_t end, Nesting nesting, Rule *parent, bool &invalid_rule);
    void consume_block_contents(size_t i, size_t end, Block block, Nesting nesting, Rule *parent,
                                size_t nested_start, Rules *children);
    void consume_rule_list_or_nested_declarations(size_t i, size_t end, Nesting nesting, Rule *parent,
                                                  Rules &children);
    void emit_declarations_rule(Block block, Nesting nesting, Rule *parent, size_t start, Rules &children);
    bool consume_declaration(size_t i, size_t end, Block block);

    /* --- preludes --- */
    void consume_erroneous_at_rule(size_t &i, size_t end);
    bool end_of_prelude_without_block(size_t &i, size_t end);
    bool end_of_prelude_with_block(size_t &i, size_t end);
    bool consume_string_or_url(size_t &i, size_t end, std::string_view &out);
    bool consume_layer_name(size_t &i, size_t end, std::vector<std::string_view> &out);
    bool consume_keyframe_keys(size_t &i, size_t end, std::vector<KeyframeOffset> &out);
    /* opens rule's block at i (a '{'), fills it, and moves past it */
    template <typename F> void with_block(size_t &i, F fill)
    {
        size_t close = block_close(i);
        fill(i + 1, close);
        i = next(i);
    }

    StyleSheet &s_;
    ParseOptions o_;
    std::vector<Declaration> decls_; /* Blink's parsed_properties_ */
    bool in_nested_style_rule_ = false;
};

void Parser::tokenize(std::string source)
{
    s_.source_ = std::move(source);
    s_.tokenizer_ = std::make_unique<Tokenizer>(s_.source_);
    Tokenizer &tz = *s_.tokenizer_;
    std::vector<uint32_t> open;
    for (;;) {
        Token tok = tz.next();
        if (tok.type == TokenType::End)
            break;
        size_t i = s_.tokens_.size();
        s_.tokens_.push_back(tok);
        s_.offsets_.push_back(static_cast<uint32_t>(tz.previous_offset()));
        s_.ends_.push_back(static_cast<uint32_t>(tz.offset()));
        s_.match_.push_back(UINT32_MAX);
        if (tok.block == BlockType::Start) {
            open.push_back(static_cast<uint32_t>(i));
        } else if (tok.block == BlockType::End && !open.empty()) {
            s_.match_[open.back()] = static_cast<uint32_t>(i);
            open.pop_back();
        }
    }
    /* unclosed blocks run to the end */
}

void Parser::parse_sheet()
{
    size_t i = 0;
    consume_rule_list(i, t().size(), kTopLevelRules, true, Nesting::None, nullptr, s_.rules);
}

void Parser::parse_declarations(std::vector<Declaration> &out)
{
    consume_block_contents(0, t().size(), Block::Style, Nesting::None, nullptr, kNone, nullptr);
    out = std::move(decls_);
    decls_.clear();
}

/* Blink's ComputeNewAllowedRules: @charset, then @layer statements, @import, @namespace */
static Allowed after_rule(Allowed allowed, const Rule &rule, bool &seen_import_or_namespace)
{
    switch (rule.type) {
    case RuleType::Charset: return allowed & ~bit(AtRule::Charset);
    case RuleType::LayerStatement:
        if (!seen_import_or_namespace) /* any number before @import; later they're regular rules */
            return allowed & ~bit(AtRule::Charset);
        break;
    case RuleType::Import: seen_import_or_namespace = true; return allowed & ~bit(AtRule::Charset);
    case RuleType::Namespace:
        seen_import_or_namespace = true;
        return allowed & ~(bit(AtRule::Charset) | bit(AtRule::Import));
    default: break;
    }
    return allowed & ~(bit(AtRule::Charset) | bit(AtRule::Import) | bit(AtRule::Namespace));
}

void Parser::consume_rule_list(size_t &i, size_t end, Allowed allowed, bool top_level, Nesting nesting,
                               Rule *parent, Rules &out)
{
    bool seen_import_or_namespace = false;
    while (i < end) {
        std::unique_ptr<Rule> rule;
        switch (t()[i].type) {
        case TokenType::Whitespace: i++; continue;
        case TokenType::AtKeyword: rule = consume_at_rule(i, end, allowed, nesting, parent); break;
        case TokenType::CDO:
        case TokenType::CDC:
            if (top_level) {
                i++;
                continue;
            }
            [[fallthrough]];
        default: rule = consume_qualified_rule(i, end, allowed, nesting, parent); break;
        }
        if (rule) {
            allowed = after_rule(allowed, *rule, seen_import_or_namespace);
            if (rule->type != RuleType::Charset) /* it only names the encoding, already decided */
                out.push_back(std::move(rule));
        }
    }
}

void Parser::consume_erroneous_at_rule(size_t &i, size_t end)
{
    i = skip_until(i, end, TokenType::LeftBrace, TokenType::Semicolon);
    if (i < end)
        i = next(i); /* the block, or the ';' */
}

bool Parser::end_of_prelude_without_block(size_t &i, size_t end)
{
    i = skip_ws(i, end);
    if (i >= end)
        return true;
    if (t()[i].type == TokenType::Semicolon) {
        i++;
        return true;
    }
    consume_erroneous_at_rule(i, end);
    return false; /* we expected no block */
}

bool Parser::end_of_prelude_with_block(size_t &i, size_t end)
{
    i = skip_ws(i, end);
    if (i >= end)
        return false; /* we expected a block */
    if (t()[i].type == TokenType::LeftBrace)
        return true;
    consume_erroneous_at_rule(i, end);
    return false;
}

std::unique_ptr<Rule> Parser::consume_at_rule(size_t &i, size_t end, Allowed allowed, Nesting nesting,
                                              Rule *parent)
{
    std::string_view name = t()[i].value;
    i = skip_ws(i + 1, end);
    return consume_at_rule_contents(at_rule_id(name), name, i, end, allowed, nesting, parent);
}

/* "a <string> or a url()" (Blink's ConsumeStringOrURI) */
bool Parser::consume_string_or_url(size_t &i, size_t end, std::string_view &out)
{
    if (i >= end)
        return false;
    const Token &tok = t()[i];
    if (tok.type == TokenType::String || tok.type == TokenType::Url) {
        out = tok.value;
        i = skip_ws(i + 1, end);
        return true;
    }
    if (tok.is_function("url")) { /* url("...") */
        size_t close = block_close(i), j = skip_ws(i + 1, close);
        if (j >= close || t()[j].type != TokenType::String)
            return false;
        std::string_view value = t()[j].value;
        if (skip_ws(j + 1, close) != close)
            return false;
        out = value;
        i = skip_ws(next(i), end);
        return true;
    }
    return false;
}

/* <layer-name> = <ident> [ '.' <ident> ]*, no whitespace inside */
bool Parser::consume_layer_name(size_t &i, size_t end, std::vector<std::string_view> &out)
{
    if (type(i, end) != TokenType::Ident || css_wide_keyword(t()[i].value))
        return false;
    out.push_back(t()[i].value);
    i++;
    while (i + 1 < end && t()[i].is_delim('.') && t()[i + 1].type == TokenType::Ident) {
        out.push_back(t()[i + 1].value);
        i += 2;
    }
    i = skip_ws(i, end);
    return true;
}

std::unique_ptr<Rule> Parser::consume_at_rule_contents(AtRule id, std::string_view name, size_t &i, size_t end,
                                                       Allowed allowed, Nesting nesting, Rule *parent)
{
    if (id == AtRule::Invalid || !(allowed & bit(id))) {
        consume_erroneous_at_rule(i, end);
        return nullptr; /* unknown, or not allowed here */
    }
    auto rule = std::make_unique<Rule>();
    rule->parent = parent;
    auto prelude_to_block = [&]() { /* the prelude up to a '{' (or ';', which ends it in error) */
        size_t b = i;
        i = skip_until(i, end, TokenType::LeftBrace, TokenType::Semicolon);
        rule->prelude = trimmed(b, i);
    };

    switch (id) {
    case AtRule::Invalid: break;
    case AtRule::Charset: {
        if (type(i, end) != TokenType::String) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        i++;
        if (!end_of_prelude_without_block(i, end))
            return nullptr;
        rule->type = RuleType::Charset;
        return rule;
    }
    case AtRule::Import: {
        rule->type = RuleType::Import;
        if (!consume_string_or_url(i, end, rule->url)) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        if (type(i, end) == TokenType::Ident && t()[i].is_ident("layer")) {
            rule->import_layer = true;
            rule->layers.push_back({ std::string_view() }); /* anonymous */
            i = skip_ws(i + 1, end);
        } else if (t()[i].is_function("layer")) {
            size_t close = block_close(i), j = skip_ws(i + 1, close);
            std::vector<std::string_view> layer;
            if (consume_layer_name(j, close, layer) && j == close) {
                rule->import_layer = true;
                rule->layers.push_back(std::move(layer));
                i = skip_ws(next(i), end);
            } /* else: <general-enclosed>, for the media query list */
        }
        if (t()[i].is_function("supports")) {
            size_t close = block_close(i);
            rule->import_supports = trimmed(i + 1, close);
            i = skip_ws(next(i), end);
        }
        size_t b = i;
        i = skip_until(i, end, TokenType::LeftBrace, TokenType::Semicolon);
        rule->prelude = trimmed(b, i); /* the media query list */
        if (!end_of_prelude_without_block(i, end))
            return nullptr;
        return rule;
    }
    case AtRule::Namespace: {
        rule->type = RuleType::Namespace;
        if (type(i, end) == TokenType::Ident) {
            rule->name = t()[i].value;
            i = skip_ws(i + 1, end);
        }
        if (!consume_string_or_url(i, end, rule->url)) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        if (!end_of_prelude_without_block(i, end))
            return nullptr;
        return rule;
    }
    case AtRule::Media:
    case AtRule::Supports:
    case AtRule::Container: {
        rule->type = id == AtRule::Media      ? RuleType::Media
                     : id == AtRule::Supports ? RuleType::Supports
                                              : RuleType::Container;
        prelude_to_block();
        if (id != AtRule::Media && rule->prelude.empty()) { /* a condition is required */
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        with_block(i, [&](size_t b, size_t e) {
            consume_rule_list_or_nested_declarations(b, e, nesting, parent, rule->children);
        });
        return rule;
    }
    case AtRule::StartingStyle: {
        rule->type = RuleType::StartingStyle;
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        with_block(i, [&](size_t b, size_t e) {
            consume_rule_list_or_nested_declarations(b, e, nesting, parent, rule->children);
        });
        return rule;
    }
    case AtRule::Layer: {
        std::vector<std::vector<std::string_view>> names;
        while (i < end && t()[i].type != TokenType::LeftBrace && t()[i].type != TokenType::Semicolon) {
            if (!names.empty()) {
                if (t()[i].type != TokenType::Comma) {
                    consume_erroneous_at_rule(i, end);
                    return nullptr;
                }
                i = skip_ws(i + 1, end);
            }
            std::vector<std::string_view> layer;
            if (!consume_layer_name(i, end, layer)) {
                consume_erroneous_at_rule(i, end);
                return nullptr;
            }
            names.push_back(std::move(layer));
        }
        if (i >= end || t()[i].type == TokenType::Semicolon) { /* a statement: @layer a, b; */
            if (names.empty() || nesting == Nesting::Style) { /* not a group rule, so never nested */
                consume_erroneous_at_rule(i, end);
                return nullptr;
            }
            if (!end_of_prelude_without_block(i, end))
                return nullptr;
            rule->type = RuleType::LayerStatement;
            rule->layers = std::move(names);
            return rule;
        }
        if (names.size() > 1) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        rule->type = RuleType::LayerBlock;
        rule->layers = names.empty() ? std::vector<std::vector<std::string_view>>{ { std::string_view() } }
                                     : std::move(names);
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        with_block(i, [&](size_t b, size_t e) {
            consume_rule_list_or_nested_declarations(b, e, nesting, parent, rule->children);
        });
        return rule;
    }
    case AtRule::Scope: {
        rule->type = RuleType::Scope;
        prelude_to_block(); /* empty: scoped to the style sheet's owner's parent */
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        Rule *scope = rule.get();
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, Block::Scope, Nesting::Scope, scope, 0, &scope->children);
        });
        return rule;
    }
    case AtRule::FontFace:
    case AtRule::ViewTransition: {
        rule->type = id == AtRule::FontFace ? RuleType::FontFace : RuleType::ViewTransition;
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, Block::Descriptors, Nesting::None, nullptr, kNone, nullptr);
        });
        rule->declarations = std::move(decls_);
        decls_.clear();
        return rule;
    }
    case AtRule::FontFeatureValues: {
        rule->type = RuleType::FontFeatureValues;
        prelude_to_block(); /* the font family names */
        if (rule->prelude.empty()) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, Block::FontFeatureValues, Nesting::None, nullptr, kNone, &rule->children);
        });
        rule->declarations = std::move(decls_);
        decls_.clear();
        return rule;
    }
    case AtRule::Stylistic:
    case AtRule::Styleset:
    case AtRule::CharacterVariant:
    case AtRule::Swash:
    case AtRule::Ornaments:
    case AtRule::Annotation:
    case AtRule::PageMargin: {
        rule->type = id == AtRule::PageMargin ? RuleType::PageMargin : RuleType::FontFeature;
        rule->name = name;
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        Block block = id == AtRule::PageMargin ? Block::Style : Block::Descriptors;
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, block, Nesting::None, nullptr, kNone, nullptr);
        });
        rule->declarations = std::move(decls_);
        decls_.clear();
        return rule;
    }
    case AtRule::FontPaletteValues:
    case AtRule::PositionTry:
    case AtRule::Property: {
        /* a dashed name: --palette, --try, --property */
        rule->type = id == AtRule::FontPaletteValues ? RuleType::FontPaletteValues
                     : id == AtRule::PositionTry     ? RuleType::PositionTry
                                                     : RuleType::Property;
        if (type(i, end) != TokenType::Ident || !dashed(t()[i].value)) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        rule->name = t()[i].value;
        i++;
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        Block block = id == AtRule::PositionTry ? Block::PositionTry : Block::Descriptors;
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, block, Nesting::None, nullptr, kNone, nullptr);
        });
        rule->declarations = std::move(decls_);
        decls_.clear();
        return rule;
    }
    case AtRule::CounterStyle: {
        rule->type = RuleType::CounterStyle;
        if (type(i, end) != TokenType::Ident || css_wide_keyword(t()[i].value) || t()[i].is_ident("none")) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        rule->name = t()[i].value;
        i++;
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, Block::Descriptors, Nesting::None, nullptr, kNone, nullptr);
        });
        rule->declarations = std::move(decls_);
        decls_.clear();
        return rule;
    }
    case AtRule::Keyframes:
    case AtRule::WebkitKeyframes: {
        rule->type = RuleType::Keyframes;
        rule->webkit_prefixed = id == AtRule::WebkitKeyframes;
        const Token *n = i < end ? &t()[i] : nullptr;
        if (n && n->type == TokenType::Ident && !css_wide_keyword(n->value) && !n->is_ident("none")) {
            rule->name = n->value;
        } else if (n && n->type == TokenType::String && !n->value.empty()) {
            rule->name = n->value;
        } else {
            consume_erroneous_at_rule(i, end);
            return nullptr; /* expected a name */
        }
        i = skip_ws(i + 1, end);
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        with_block(i, [&](size_t b, size_t e) {
            consume_rule_list(b, e, kKeyframeRules, false, Nesting::None, nullptr, rule->children);
        });
        return rule;
    }
    case AtRule::Page: {
        rule->type = RuleType::Page;
        prelude_to_block(); /* the page selector */
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        Rule *page = rule.get();
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, Block::Page, Nesting::None, nullptr, kNone, &page->children);
        });
        rule->declarations = std::move(decls_);
        decls_.clear();
        return rule;
    }
    case AtRule::Function: {
        /* @function --name(<parameters>) [returns <type>]? { ... } */
        rule->type = RuleType::Function;
        if (type(i, end) != TokenType::Function || !dashed(t()[i].value)) {
            consume_erroneous_at_rule(i, end);
            return nullptr;
        }
        rule->name = t()[i].value;
        prelude_to_block();
        if (!end_of_prelude_with_block(i, end))
            return nullptr;
        Rule *fn = rule.get();
        with_block(i, [&](size_t b, size_t e) {
            consume_block_contents(b, e, Block::Function, Nesting::Function, nullptr, 0, &fn->children);
        });
        rule->declarations = std::move(decls_);
        decls_.clear();
        return rule;
    }
    }
    consume_erroneous_at_rule(i, end);
    return nullptr;
}

std::unique_ptr<Rule> Parser::consume_qualified_rule(size_t &i, size_t end, Allowed allowed, Nesting nesting,
                                                     Rule *parent)
{
    if (allowed & kQualifiedStyle) {
        bool ignored = false; /* only matters when nested */
        return consume_style_rule(i, end, nesting, parent, false, ignored);
    }
    if (allowed & kQualifiedKeyframe)
        return consume_keyframe_rule(i, end);
    /* consumed per css-syntax even where none is allowed, so lists recover */
    i = skip_until(i, end, TokenType::LeftBrace);
    if (i < end)
        i = next(i);
    return nullptr;
}

/* <keyframe-selector># = [ from | to | <percentage> | <timeline-range-name> <percentage> ]# */
bool Parser::consume_keyframe_keys(size_t &i, size_t end, std::vector<KeyframeOffset> &out)
{
    for (;;) {
        i = skip_ws(i, end);
        if (i >= end)
            return false;
        const Token &tok = t()[i];
        if (tok.type == TokenType::Percentage && tok.number >= 0 && tok.number <= 100) {
            out.push_back({ {}, tok.number / 100 });
            i = skip_ws(i + 1, end);
        } else if (tok.is_ident("from") || tok.is_ident("to")) {
            out.push_back({ {}, tok.is_ident("from") ? 0.0 : 1.0 });
            i = skip_ws(i + 1, end);
        } else if (tok.type == TokenType::Ident) {
            static const char *const kRanges[] = { "normal", "cover", "contain", "entry", "exit", "entry-crossing",
                                                   "exit-crossing", "scroll" };
            bool known = false;
            for (const char *r : kRanges)
                known = known || tok.is_ident(r);
            size_t j = skip_ws(i + 1, end);
            if (!known || type(j, end) != TokenType::Percentage)
                return false;
            out.push_back({ tok.value, t()[j].number / 100 });
            i = skip_ws(j + 1, end);
        } else {
            return false;
        }
        if (type(i, end) != TokenType::Comma)
            return true;
        i++;
    }
}

std::unique_ptr<Rule> Parser::consume_keyframe_rule(size_t &i, size_t end)
{
    auto rule = std::make_unique<Rule>();
    rule->type = RuleType::Keyframe;
    size_t b = i;
    bool ok = consume_keyframe_keys(i, end, rule->keys);
    i = skip_ws(i, end);
    rule->prelude = trimmed(b, i);
    if (type(i, end) != TokenType::LeftBrace) {
        ok = false; /* junk after the prelude */
        i = skip_until(i, end, TokenType::LeftBrace);
    }
    if (i >= end)
        return nullptr; /* no block */
    with_block(i, [&](size_t bb, size_t e) {
        consume_block_contents(bb, e, Block::Keyframe, Nesting::None, nullptr, kNone, nullptr);
    });
    rule->declarations = std::move(decls_);
    decls_.clear();
    return ok ? std::move(rule) : nullptr;
}

/* CSSVariableParser::StartsCustomPropertyDeclaration: "--x:" can't start a style rule */
static bool starts_custom_property(const std::vector<Token> &t, size_t i, size_t end)
{
    if (i >= end || t[i].type != TokenType::Ident || !dashed(t[i].value))
        return false;
    for (i++; i < end && t[i].type == TokenType::Whitespace; i++) {
    }
    return i < end && t[i].type == TokenType::Colon;
}

std::unique_ptr<Rule> Parser::consume_style_rule(size_t &i, size_t end, Nesting nesting, Rule *parent, bool nested,
                                                 bool &invalid_rule)
{
    bool custom_property_ambiguity = starts_custom_property(t(), i, end);
    /* the selector list; a nested one is cut short by ';' */
    size_t b = i;
    i = nested ? skip_until(i, end, TokenType::LeftBrace, TokenType::Semicolon)
               : skip_until(i, end, TokenType::LeftBrace);
    Range prelude = trimmed(b, i);
    if (type(i, end) != TokenType::LeftBrace)
        return nullptr; /* no block (a ';' is left for the caller) */
    if (custom_property_ambiguity) {
        if (!nested)
            i = next(i); /* the block goes too */
        return nullptr;  /* nested: the caller drops the bad declaration's remnants */
    }
    if (prelude.empty()) { /* "valid in the current context": the selector parses */
        i = next(i);
        invalid_rule = true;
        return nullptr;
    }
    auto rule = std::make_unique<Rule>();
    rule->type = RuleType::Style;
    rule->prelude = prelude;
    rule->parent = nesting == Nesting::Style || nesting == Nesting::Scope ? parent : nullptr;
    Rule *self = rule.get();
    std::vector<Declaration> outer;
    std::swap(outer, decls_);
    with_block(i, [&](size_t bb, size_t e) {
        consume_block_contents(bb, e, Block::Style, Nesting::Style, self, kNone, &self->children);
    });
    rule->declarations = std::move(decls_);
    decls_ = std::move(outer);
    return rule;
}

/* Blink's AllowedNestedRules */
static Allowed allowed_nested(Block block, bool in_nested_style_rule)
{
    switch (block) {
    case Block::Scope:
        if (!in_nested_style_rule)
            return kRegularRules;
        [[fallthrough]];
    case Block::Style: return kNestedGroupRules;
    case Block::Page: return kPageMarginRules;
    case Block::Function: return kConditionalRules;
    case Block::FontFeatureValues: return kFontFeatureRules;
    default: return 0;
    }
}

std::unique_ptr<Rule> Parser::consume_nested_rule(const AtRule *id, std::string_view name, Block block, size_t &i,
                                                  size_t end, Nesting nesting, Rule *parent, bool &invalid_rule)
{
    /* the child's declarations are its own: keep ours aside meanwhile */
    std::vector<Declaration> outer;
    std::swap(outer, decls_);
    bool was_nested = in_nested_style_rule_;
    in_nested_style_rule_ = in_nested_style_rule_ || block == Block::Style;
    std::unique_ptr<Rule> child;
    if (!id)
        child = consume_style_rule(i, end, nesting, parent, true, invalid_rule);
    else
        child = consume_at_rule_contents(*id, name, i, end, allowed_nested(block, in_nested_style_rule_), nesting,
                                         parent);
    in_nested_style_rule_ = was_nested;
    decls_ = std::move(outer);
    return child;
}

/* Declarations that come after a nested rule stay in place, in a rule of their own */
void Parser::emit_declarations_rule(Block block, Nesting nesting, Rule *parent, size_t start, Rules &children)
{
    if (block == Block::Page) /* @page shifts them to the top instead */
        return;
    if (start == kNone || start >= decls_.size())
        return;
    auto rule = std::make_unique<Rule>();
    rule->type = RuleType::NestedDeclarations;
    rule->nesting = nesting;
    rule->parent = parent;
    rule->declarations.assign(decls_.begin() + static_cast<std::ptrdiff_t>(start), decls_.end());
    decls_.resize(start);
    children.push_back(std::move(rule));
}

void Parser::consume_rule_list_or_nested_declarations(size_t i, size_t end, Nesting nesting, Rule *parent,
                                                      Rules &children)
{
    if (nesting == Nesting::Style || nesting == Nesting::Function) {
        /* a nested group rule (.a { @media ... { color: red } }) holds declarations too */
        consume_block_contents(i, end, nesting == Nesting::Function ? Block::Function : Block::Style, nesting, parent,
                               0, &children);
    } else {
        consume_rule_list(i, end, kRegularRules, false, nesting, parent, children);
    }
}

/* CSS Syntax "consume a block's contents": declarations and nested rules */
void Parser::consume_block_contents(size_t i, size_t end, Block block, Nesting nesting, Rule *parent,
                                    size_t nested_start, Rules *children)
{
    while (i < end) {
        const Token &tok = t()[i];
        switch (tok.type) {
        case TokenType::Whitespace:
        case TokenType::Semicolon: i++; continue;
        case TokenType::AtKeyword: {
            std::string_view name = tok.value;
            AtRule id = at_rule_id(name);
            i = skip_ws(i + 1, end);
            bool ignored = false;
            std::unique_ptr<Rule> child = consume_nested_rule(&id, name, block, i, end, nesting, parent, ignored);
            if (child && children) {
                emit_declarations_rule(block, nesting, parent, nested_start, *children);
                nested_start = decls_.size();
                children->push_back(std::move(child));
            }
            continue;
        }
        case TokenType::Ident: {
            size_t decl_end = skip_until(i, end, TokenType::Semicolon);
            if (consume_declaration(i, decl_end, block)) {
                i = decl_end < end ? decl_end + 1 : decl_end;
                continue;
            }
            /* retry as a nested rule; without a {} before the ';' it can't be one
               (Blink skips the retry when the failed declaration ends on ';') */
            if (skip_until(i, decl_end, TokenType::LeftBrace) == decl_end) {
                i = decl_end < end ? decl_end + 1 : decl_end;
                continue;
            }
            break;
        }
        default: break;
        }
        /* a nested style rule, where nesting is allowed */
        if (tok.type != TokenType::Function && nesting != Nesting::None && nesting != Nesting::Function) {
            bool invalid_rule = false;
            std::unique_ptr<Rule> child = consume_nested_rule(nullptr, {}, block, i, end, nesting, parent, invalid_rule);
            if (child) {
                if (children) {
                    emit_declarations_rule(block, nesting, parent, nested_start, *children);
                    nested_start = decls_.size();
                    children->push_back(std::move(child));
                }
                continue;
            }
            if (invalid_rule) /* the rule was well-formed, its selector wasn't: go on after its block */
                continue;
        }
        /* error recovery: the remnants of a bad declaration */
        i = skip_until(i, end, TokenType::Semicolon);
        if (i < end)
            i++;
    }
    if (children) /* declarations after the last nested rule */
        emit_declarations_rule(block, nesting, parent, nested_start, *children);
}

/* "consume a declaration" from tokens [i, end): end is the ';' (or the block's end) */
bool Parser::consume_declaration(size_t i, size_t end, Block block)
{
    std::string_view name = t()[i].value;
    size_t j = skip_ws(i + 1, end);
    if (type(j, end) != TokenType::Colon)
        return false;
    j = skip_ws(j + 1, end);

    /* in @page, size is the page size descriptor (pages.cc reads it), not the css-sizing property */
    bool descriptor = block == Block::Descriptors || block == Block::FontFeatureValues ||
                      (block == Block::Function && !dashed(name)) ||
                      (block == Block::Page && equal_ignoring_ascii_case(name, "size"));
    bool custom = dashed(name) && !descriptor;
    PropertyId id = PropertyId::Invalid;
    if (custom) {
        if (block != Block::Style && block != Block::Scope && block != Block::Keyframe && block != Block::Function)
            return false;
    } else if (!descriptor) {
        id = property_by_name(name);
        if (id == PropertyId::Invalid)
            return false;
    }

    /* the value, and a trailing !important */
    Range value = trimmed(j, end);
    bool important = false;
    if (!value.empty() && t()[value.end - 1].is_ident("important")) {
        size_t k = value.end - 1;
        while (k > value.begin && t()[k - 1].type == TokenType::Whitespace)
            k--;
        if (k > value.begin && t()[k - 1].is_delim('!')) {
            if (block == Block::Keyframe || block == Block::PositionTry || descriptor)
                return false; /* !important isn't allowed here */
            important = true;
            value = trimmed(value.begin, k - 1);
        }
    }
    /* what every value needs: no bad strings or urls, nothing closed that wasn't opened;
       and a {}-block only in a custom property */
    for (size_t k = value.begin; k < value.end; k = next(k)) {
        const Token &v = t()[k];
        if (v.type == TokenType::BadString || v.type == TokenType::BadUrl)
            return false;
        if ((v.type == TokenType::RightParen || v.type == TokenType::RightBracket ||
             v.type == TokenType::RightBrace) &&
            v.block == BlockType::None)
            return false;
        if (v.type == TokenType::LeftBrace && !custom)
            return false;
    } /* (a block still open at the end of the sheet is closed by it: fine) */
    if (!custom && value.empty())
        return false;
    if (id != PropertyId::Invalid && o_.check && !o_.check(o_.check_ctx, id, &t()[value.begin], value.end - value.begin))
        return false;

    decls_.push_back({ id, name, value, important });
    return true;
}

std::string_view StyleSheet::text(Range r) const
{
    if (r.empty())
        return {};
    return std::string_view(source_).substr(offsets_[r.begin], ends_[r.end - 1] - offsets_[r.begin]);
}

std::string StyleSheet::serialize(Range r) const
{
    std::string out;
    for (uint32_t i = r.begin; i < r.end; i++)
        tokens_[i].serialize(out);
    return out;
}

std::unique_ptr<StyleSheet> parse_stylesheet(std::string source, const ParseOptions &options)
{
    auto sheet = std::make_unique<StyleSheet>();
    Parser p(*sheet, options);
    p.tokenize(std::move(source));
    p.parse_sheet();
    return sheet;
}

std::unique_ptr<StyleSheet> parse_declarations(std::string source, std::vector<Declaration> &out,
                                               const ParseOptions &options)
{
    auto sheet = std::make_unique<StyleSheet>();
    Parser p(*sheet, options);
    p.tokenize(std::move(source));
    p.parse_declarations(out);
    return sheet;
}

} // namespace veyra::css

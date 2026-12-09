/* The parsed form of a style sheet: a tree of rules whose preludes and values stay as
 * token ranges (the selector, media-query and value parsers read them from there).
 *
 * Rule kinds follow Blink's StyleRuleBase types
 * (third_party/blink/renderer/core/css/style_rule.h at 281b1cd8e528). */
#pragma once

#include "../properties/properties.gen.h"
#include "token.h"
#include "tokenizer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace veyra::css {

/* [begin, end) in StyleSheet's token array */
struct Range {
    uint32_t begin = 0, end = 0;
    bool empty() const { return begin >= end; }
};

enum class RuleType : uint8_t {
    Style,
    Charset,
    Import,
    Namespace,
    Media,
    Supports,
    Container,
    LayerBlock,
    LayerStatement,
    Scope,
    StartingStyle,
    FontFace,
    FontFeatureValues,
    FontFeature, /* @stylistic, @swash and the other font-feature-values blocks */
    FontPaletteValues,
    Keyframes,
    Keyframe,
    Page,
    PageMargin,
    Property,
    CounterStyle,
    PositionTry,
    ViewTransition,
    Function,
    NestedDeclarations,
};

/* What encloses a rule being parsed (CSS Nesting) */
enum class Nesting : uint8_t { None, Style, Scope, Function };

struct Declaration {
    PropertyId id = PropertyId::Invalid; /* Invalid for custom properties and descriptors */
    std::string_view name;
    Range value;
    bool important = false;
};

/* One keyframe selector: `from`, `to`, 40%, or `cover 40%` (then range_name is set) */
struct KeyframeOffset {
    std::string_view range_name;
    double offset = 0;
};

struct Rule {
    RuleType type = RuleType::Style;
    Rule *parent = nullptr;      /* the enclosing style or scope rule, for nesting */
    Nesting nesting = Nesting::None;
    std::string_view name;       /* @namespace prefix, @keyframes / @property / @counter-style / @function name,
                                    @font-feature-values family, @page selector */
    std::string_view url;        /* @import, @namespace */
    Range prelude;               /* selector list, media query list, condition... */
    Range import_supports;       /* @import supports(...) */
    bool import_layer = false;
    bool webkit_prefixed = false; /* @-webkit-keyframes */
    /* @layer names (each a dotted path of idents; an anonymous layer is one empty name) */
    std::vector<std::vector<std::string_view>> layers;
    std::vector<KeyframeOffset> keys; /* Keyframe */
    std::vector<Declaration> declarations;
    std::vector<std::unique_ptr<Rule>> children;
};

class Parser;

class StyleSheet {
public:
    std::vector<std::unique_ptr<Rule>> rules;

    /* the source text of a token range, and its tokens */
    std::string_view text(Range r) const;
    std::string serialize(Range r) const;
    const Token *tokens(Range r) const { return tokens_.data() + r.begin; }
    size_t token_count() const { return tokens_.size(); }

private:
    friend class Parser;
    std::string source_; /* tokens point into it: keep it in place */
    std::unique_ptr<Tokenizer> tokenizer_;
    std::vector<Token> tokens_;
    std::vector<uint32_t> offsets_, ends_; /* byte range of each token in source_ */
    std::vector<uint32_t> match_;          /* for a block opener, its closer (else UINT32_MAX) */
};

struct ParseOptions {
    /* Optional per-property check of a declaration's value; false drops the declaration
       (the value parsers plug in here). Without it every value of the right shape is kept. */
    bool (*check)(void *ctx, PropertyId id, const Token *value, size_t count) = nullptr;
    void *check_ctx = nullptr;
};

std::unique_ptr<StyleSheet> parse_stylesheet(std::string source, const ParseOptions &options);
/* the declarations of a style attribute or the like; the returned sheet owns their text */
std::unique_ptr<StyleSheet> parse_declarations(std::string source, std::vector<Declaration> &out,
                                               const ParseOptions &options);

} // namespace veyra::css

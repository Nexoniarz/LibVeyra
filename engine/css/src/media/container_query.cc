/* Container queries: see container_query.h */
#include "container_query.h"

#include "media_query.h"

#include <algorithm>

namespace aperture::css {

namespace {

bool one_of(std::string_view f, std::initializer_list<std::string_view> list)
{
    return std::find(list.begin(), list.end(), f) != list.end();
}

/* container_query_parser.cc's SizeFeatureSet */
bool size_allowed(std::string_view f)
{
    return one_of(f, { "width", "min-width", "max-width", "height", "min-height", "max-height", "inline-size",
                       "min-inline-size", "max-inline-size", "block-size", "min-block-size", "max-block-size",
                       "aspect-ratio", "min-aspect-ratio", "max-aspect-ratio", "orientation" });
}
bool size_without_value(std::string_view f)
{
    return one_of(f, { "width", "height", "inline-size", "block-size", "aspect-ratio", "orientation" });
}
const MediaFeatureSet kSizeFeatures { size_allowed, size_without_value, size_without_value };

/* StateFeatureSet (CSSScrolledContainerQueries is experimental: on) */
bool state_allowed(std::string_view f) { return one_of(f, { "stuck", "snapped", "scrollable", "scrolled" }); }
bool always(std::string_view) { return true; }
bool never(std::string_view) { return false; }
const MediaFeatureSet kStateFeatures { state_allowed, always, never };

/* the trimmed text of tokens [a, b) of a stream over source */
std::string text_of(const SourceTokens &source, const Stream &s, size_t a, size_t b)
{
    size_t base = static_cast<size_t>(s.data() - source.tokens.data());
    while (b > a && source.tokens[base + b - 1].type == TokenType::Whitespace)
        b--;
    while (a < b && source.tokens[base + a].type == TokenType::Whitespace)
        a++;
    if (a >= b)
        return {};
    return std::string(source.text.substr(source.begin[base + a], source.end[base + b - 1] - source.begin[base + a]));
}

/* a <style-feature>, all of s: --name, or --name: <declaration-value>?
   (custom properties only, as Chrome 156 ships style queries; no ranges) */
ConditionalNodePtr consume_style_feature(const SourceTokens &source, Stream &s)
{
    size_t start = s.save();
    s.consume_ws();
    const Token &name = s.peek();
    if (name.type != TokenType::Ident || name.value.size() < 3 || name.value[0] != '-' || name.value[1] != '-') {
        s.restore(start);
        return nullptr;
    }
    std::string n(name.value);
    s.consume_including_ws();
    if (s.at_end())
        return std::make_shared<StyleFeatureNode>(std::move(n), std::nullopt);
    if (s.peek().type != TokenType::Colon) {
        s.restore(start);
        return nullptr;
    }
    s.consume();
    size_t a = s.save();
    while (!s.at_end()) {
        if (s.peek().block == BlockType::Start)
            s.block();
        else
            s.consume();
    }
    return std::make_shared<StyleFeatureNode>(std::move(n), text_of(source, s, a, s.save()));
}

class ContainerQueryParser final : public ConditionalParser {
  public:
    explicit ContainerQueryParser(const SourceTokens &source) : ConditionalParser(source) {}
    using ConditionalParser::consume_condition;

  protected:
    /* ConsumeLeaf: a <size-feature> */
    ConditionalNodePtr consume_leaf(Stream &s) override
    {
        size_t save = s.save();
        s.consume_ws();
        if (ConditionalNodePtr q = consume_media_feature(s, kSizeFeatures); q && s.at_end())
            return q;
        s.restore(save);
        return nullptr;
    }

    /* ConsumeFunction: style( <style-query> ), scroll-state( <scroll-state-query> ) */
    ConditionalNodePtr consume_function(Stream &s) override
    {
        const Token &fn = s.peek();
        bool style = fn.is_ident("style"), state = fn.is_ident("scroll-state");
        if (!style && !state)
            return nullptr;
        size_t save = s.save();
        Stream inner = s.block();
        inner.consume_ws();
        ConditionalNodePtr q = feature_query(inner, style);
        if (!q || !inner.at_end()) {
            s.restore(save);
            return nullptr;
        }
        return ConditionalNode::make_function(std::move(q), style ? "style" : "scroll-state");
    }

  private:
    /* ConsumeFeatureQuery: one feature, or a condition over them */
    ConditionalNodePtr feature_query(Stream &s, bool style)
    {
        size_t save = s.save();
        ConditionalNodePtr f = style ? consume_style_feature(source_, s) : consume_media_feature(s, kStateFeatures);
        if (f && s.at_end())
            return f;
        s.restore(save);
        class Nested final : public ConditionalParser {
          public:
            Nested(const SourceTokens &source, bool style) : ConditionalParser(source), style_(style) {}
            using ConditionalParser::consume_condition;

          protected:
            ConditionalNodePtr consume_leaf(Stream &s) override
            {
                return style_ ? consume_style_feature(source_, s) : consume_media_feature(s, kStateFeatures);
            }
            ConditionalNodePtr consume_function(Stream &) override { return nullptr; }

          private:
            bool style_;
        };
        Nested nested(source_, style);
        return nested.consume_condition(s);
    }
};

/* which axes and container-types a query's features need (ContainerSelector) */
class Requirements final : public ConditionalVisitor {
  public:
    explicit Requirements(ContainerQuery &q) : q_(q) {}
    Kleene evaluate_media_feature(const MediaFeatureNode &node) override
    {
        if (function_ == "scroll-state") {
            q_.scroll_state = true;
            return Kleene::Unknown;
        }
        const std::string &f = node.exp().feature();
        auto has = [&](std::string_view base) {
            return f == base || f == "min-" + std::string(base) || f == "max-" + std::string(base);
        };
        if (has("width"))
            q_.axes |= ContainerQuery::Horizontal;
        else if (has("height"))
            q_.axes |= ContainerQuery::Vertical;
        else if (has("inline-size"))
            q_.axes |= ContainerQuery::Inline;
        else if (has("block-size"))
            q_.axes |= ContainerQuery::Block;
        else /* aspect-ratio, orientation */
            q_.axes |= ContainerQuery::Horizontal | ContainerQuery::Vertical;
        return Kleene::Unknown;
    }
    void enter_function(const FunctionNode &f) override { function_ = f.name(); }
    void exit_function(const FunctionNode &) override { function_.clear(); }

  private:
    ContainerQuery &q_;
    std::string function_;
};

/* ConsumeSingleContainerName: a <custom-ident>, but none and the condition's keywords */
std::optional<std::string> container_name(Stream &s)
{
    const Token &t = s.peek();
    if (t.type != TokenType::Ident)
        return std::nullopt;
    for (std::string_view reserved : { "none", "and", "not", "or", "initial", "inherit", "unset", "default",
                                       "revert", "revert-layer", "revert-rule" })
        if (t.is_ident(reserved))
            return std::nullopt;
    std::string name(t.value);
    s.consume_including_ws();
    return name;
}

/* the physical axes a container's container-type contains */
uint8_t contained_axes(const ContainerInfo &c)
{
    if (c.size)
        return ContainerQuery::Horizontal | ContainerQuery::Vertical;
    if (c.inline_size)
        return c.vertical ? ContainerQuery::Vertical : ContainerQuery::Horizontal;
    return 0;
}

/* the physical axes q needs of a container with this writing mode */
uint8_t needed_axes(const ContainerQuery &q, bool vertical)
{
    uint8_t axes = q.axes & (ContainerQuery::Horizontal | ContainerQuery::Vertical);
    if (q.axes & ContainerQuery::Inline)
        axes |= vertical ? ContainerQuery::Vertical : ContainerQuery::Horizontal;
    if (q.axes & ContainerQuery::Block)
        axes |= vertical ? ContainerQuery::Horizontal : ContainerQuery::Vertical;
    return axes;
}

/* ContainerSelector's match: the name, the container-type the features need */
bool selects(const ContainerQuery &q, const ContainerInfo &c)
{
    if (!q.name.empty() && std::find(c.names.begin(), c.names.end(), q.name) == c.names.end())
        return false;
    if (q.scroll_state && !c.scroll_state)
        return false;
    uint8_t needed = needed_axes(q, c.vertical);
    return (contained_axes(c) & needed) == needed;
}

/* the query's condition against its container */
class Evaluator final : public ConditionalVisitor {
  public:
    explicit Evaluator(const ContainerInfo &c) : c_(c)
    {
        mv_.width = c.width;
        mv_.height = c.height;
        mv_.vertical = c.vertical;
        mv_.font_size = c.font_size;
        mv_.root_font_size = c.root_font_size;
    }
    Kleene evaluate_media_feature(const MediaFeatureNode &node) override
    {
        return MediaQueryEvaluator(mv_).eval_feature(node.exp());
    }
    Kleene evaluate_style_feature(const StyleFeatureNode &node) override
    {
        std::optional<std::string> v = c_.custom ? c_.custom(node.name()) : std::nullopt;
        if (!node.value())
            return v ? Kleene::True : Kleene::False;
        if (!v)
            return node.value()->empty() ? Kleene::True : Kleene::False;
        return *v == *node.value() ? Kleene::True : Kleene::False;
    }

  private:
    const ContainerInfo &c_;
    MediaValues mv_;
};

bool query_matches(const ContainerQuery &q, ElementHandle start, const MatchDom &dom, const ContainerLookup &lookup)
{
    for (ElementHandle e = start; e; e = dom.parent(e)) {
        ContainerInfo c;
        if (!lookup || !lookup(e, c) || !selects(q, c))
            continue;
        if (!q.condition)
            return true;
        Evaluator evaluator(c);
        return q.condition->evaluate(evaluator) == Kleene::True;
    }
    return false; /* no container: the query is unknown */
}

} // namespace

std::string ContainerQuery::serialize() const
{
    std::string out;
    if (!name.empty())
        serialize_identifier(out, name);
    if (condition) {
        if (!out.empty())
            out += ' ';
        condition->serialize(out);
    }
    return out;
}

std::string ContainerQuerySet::serialize() const
{
    std::string out;
    for (size_t i = 0; i < queries.size(); i++) {
        if (i)
            out += ", ";
        out += queries[i].serialize();
    }
    return out;
}

std::optional<ContainerQuerySet> parse_container_query_set(std::string_view prelude)
{
    SourceTokens source(prelude);
    Stream s = source.stream();
    ContainerQueryParser parser(source);
    ContainerQuerySet set;
    s.consume_ws();
    do {
        s.consume_ws();
        ContainerQuery q;
        if (std::optional<std::string> name = container_name(s))
            q.name = std::move(*name);
        s.consume_ws();
        if (!s.at_end() && s.peek().type != TokenType::Comma)
            q.condition = parser.consume_condition(s);
        if (!q.condition && q.name.empty())
            return std::nullopt;
        if (q.condition) {
            Requirements r(q);
            q.condition->evaluate(r);
        }
        set.queries.push_back(std::move(q));
        s.consume_ws();
    } while (!s.at_end() && s.peek().type == TokenType::Comma && (s.consume_including_ws(), true));
    if (!s.at_end())
        return std::nullopt;
    return set;
}

bool container_query_set_matches(const ContainerQuerySet &set, ElementHandle start, const MatchDom &dom,
                                 const ContainerLookup &lookup)
{
    for (const ContainerQuery &q : set.queries)
        if (query_matches(q, start, dom, lookup))
            return true;
    return false;
}

} // namespace aperture::css

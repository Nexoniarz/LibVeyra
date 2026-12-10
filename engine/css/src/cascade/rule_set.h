/* The rules of the document's sheets, flattened and indexed for matching (css-cascade-5).
 *
 * Every selector of every style rule becomes one Entry: its selector, its declarations
 * (already parsed into longhands), the origin, layer and source order that rank it. Entries
 * are bucketed by the rightmost compound's id, first class or tag, so an element only tries
 * the rules that could name it.
 *
 * @scope rules carry a ScopeInfo the cascade checks. Not applied here: @starting-style contents
 * (they go to starting_style_rules()), @import (the
 * host loads those sheets and passes them in order). @media and @supports go through the
 * RuleConditions hook; without one they apply. Layers are ordered by first appearance of
 * their full dotted name. */
#pragma once

#include "../media/container.h"
#include "../parser/rule.h"
#include "../selectors/match.h"
#include "../selectors/parse.h"
#include "../values/longhands.h"

#include <array>
#include <bitset>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace veyra::css {

enum class CascadeOrigin : uint8_t { UserAgent, User, Author };

/* a custom property declaration: its name and value text */
struct CustomDecl {
    std::string name, text;
};

/* one declaration block, split by importance */
struct DeclBlock {
    std::vector<Longhand> normal, important;
    std::vector<CustomDecl> custom_normal, custom_important;
};

struct SheetInput {
    const StyleSheet *sheet = nullptr;
    CascadeOrigin origin = CascadeOrigin::Author;
};

struct RuleConditions {
    /* does a @media / @supports rule apply? Without it they do. Container, scope and
       starting-style rules are skipped unless this says true. */
    std::function<bool(const StyleSheet &, const Rule &)> applies;
};

/* the @container queries a rule sits inside, outermost first; all must hold */
using ContainerChain = std::vector<std::shared_ptr<const ContainerQuerySet>>;

/* an @scope rule: the roots are elements matching `start` (any element, at the top, without one: the
   document root), within the outer scope if nested; `end` (matched with :scope the root) bounds it */
struct ScopeInfo {
    std::shared_ptr<const SelectorList> start, end;
    const ScopeInfo *outer = nullptr;
};

struct RuleEntry {
    const ContainerChain *chain = nullptr;
    const ScopeInfo *scope = nullptr;
    bool starting = false;   /* inside @starting-style: only in an element's starting style */
    const ComplexSelector *selector = nullptr;
    const DeclBlock *block = nullptr;
    CascadeOrigin origin = CascadeOrigin::Author;
    uint16_t layer = 0xFFFF; /* 0xFFFF: unlayered */
    uint32_t order = 0;      /* source order across all sheets */
    /* what the selector's ancestor compounds need (bloom.h filter_hash): tags, ids, classes; 0 = unused */
    std::array<uint32_t, 4> ancestor_hashes {};
};

/* parse declarations into a block; false-valued ones are dropped */
std::unique_ptr<DeclBlock> make_block(const StyleSheet &sheet, const std::vector<Declaration> &decls);
/* a style="" attribute */
std::unique_ptr<DeclBlock> parse_style_attribute(const std::string &text);

struct StringHash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
};
using Buckets = std::unordered_map<std::string, std::vector<uint32_t>, StringHash, std::equal_to<>>;

class RuleSet {
public:
    void build(const std::vector<SheetInput> &sheets, const RuleConditions &conditions = {});

    /* the entries that might match: callers still run matches() on each */
    void candidates(ElementHandle e, const MatchDom &dom, std::vector<const RuleEntry *> &out,
                    PseudoElement pseudo = PseudoElement::None) const;

    size_t size() const { return entries_.size(); }
    /* does an element satisfy a rule's @container queries? (the style engine sets this; without
       it @container rules never apply). `pseudo`: the rule styles a pseudo-element of it. */
    std::function<bool(const ContainerChain &, ElementHandle, bool pseudo)> container_check;
    bool has_container_rules() const { return !chains_.empty(); }
    bool has_starting_rules() const { return has_starting_; }
    /* does any rule style this pseudo-element? (None: always) */
    bool has_pseudo(PseudoElement p) const { return p == PseudoElement::None || pseudos_.test(static_cast<size_t>(p)); }
    size_t layer_count() const { return layer_names_.size(); }

private:
    struct Owned {
        std::shared_ptr<const SelectorList> selectors;
        std::unique_ptr<DeclBlock> block;
    };
    void add_sheet(const SheetInput &in, const RuleConditions &c);
    void add_rules(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, CascadeOrigin origin,
                   const std::shared_ptr<const SelectorList> &parent, const std::vector<uint16_t> &layers_in,
                   const RuleConditions &c, std::string layer_prefix, const ContainerChain *chain = nullptr,
                   const ScopeInfo *scope = nullptr);
    uint16_t layer_index(const std::string &path, bool anonymous);
    std::shared_ptr<const SelectorList> scope_root_list();
    bool parse_scope_prelude(const StyleSheet &sheet, Range prelude, const std::shared_ptr<const SelectorList> &parent,
                             ScopeInfo &out);
    std::shared_ptr<const SelectorList> scope_root_;
    void index(const RuleEntry &e);

    std::vector<Owned> owned_;
    std::deque<ContainerChain> chains_;
    std::deque<ScopeInfo> scopes_;
    std::vector<RuleEntry> entries_;
    std::vector<std::string> layer_names_;
    std::unordered_map<std::string, uint16_t> layer_ids_;
    Buckets by_id_, by_class_, by_tag_;
    std::bitset<64> pseudos_;
    std::vector<uint32_t> by_pseudo_[64]; /* entries that style a pseudo-element, by which one */
    std::vector<uint32_t> universal_;
    uint32_t next_order_ = 0;
    uint32_t anon_ = 0;
    bool in_starting_ = false, has_starting_ = false;
};

} // namespace veyra::css

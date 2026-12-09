/* Counter styles (css-counter-styles-3): the predefined ones (the spec's
 * own @counter-style sheet, box/counter_styles.css, embedded) and a
 * document's @counter-style rules, and a counter value's representation
 * in one of them.
 *
 * Ours, from the spec (Blink's counter_style.cc is LGPL): the six systems'
 * algorithms (6.1), negative, range, pad, fallback, extends, symbols(). */
#pragma once

#include "../cascade/rule_set.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace aperture::css {

struct CounterStyle {
    enum class System : uint8_t { Cyclic, Numeric, Alphabetic, Symbolic, Additive, Fixed, Extends };
    System system = System::Symbolic;
    int first = 1;       /* fixed's first value */
    std::string extends; /* System::Extends: the style it extends */
    std::vector<std::string> symbols;
    std::vector<std::pair<long long, std::string>> additive; /* weight, symbol: descending */
    std::string negative_prefix = "-", negative_suffix;
    std::string prefix, suffix = ". ";
    std::vector<std::pair<long long, long long>> range; /* empty: auto */
    int pad = 0;
    std::string pad_symbol;
    std::string fallback = "decimal";
    /* which descriptors the rule gave (an extends takes the rest from its base) */
    uint32_t given = 0;
};

class CounterStyles {
  public:
    /* the predefined styles only */
    CounterStyles();
    /* and the rules of rules (later ones win, in cascade order) */
    void collect(const RuleSet &rules);

    /* value in style name, without prefix and suffix (counter(), counters()) */
    std::string representation(std::string_view name, long long value) const;
    /* a ::marker's text: prefix, representation, suffix */
    std::string marker(std::string_view name, long long value) const;
    /* a symbols() function's style (its computed Value) */
    std::string representation(const Value &symbols_function, long long value, bool with_affixes = false) const;
    bool has(std::string_view name) const;

  private:
    void add_rule(const StyleSheet &sheet, const Rule &rule);
    const CounterStyle *find(std::string_view name) const;
    /* the style with extends resolved */
    CounterStyle resolved(std::string_view name) const;
    std::string generate(const CounterStyle &s, std::string_view name, long long value, int depth) const;
    std::map<std::string, CounterStyle, std::less<>> styles_;
};

} // namespace aperture::css

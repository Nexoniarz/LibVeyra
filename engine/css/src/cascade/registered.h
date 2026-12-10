/* Registered custom properties (css-properties-values-api-1, @property): a syntax the value must
 * match, whether the property inherits, and its initial value. An unregistered custom property
 * is any token sequence and inherits; a registered one that is not set, or set to a value its
 * syntax rejects, takes its initial value (or the parent's, if it inherits). Lengths and colors
 * are kept computed (px, rgb()), so descendants inherit the resolved value. */
#pragma once

#include "../parser/rule.h"
#include "rule_set.h"

#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace veyra::css {

struct RegisteredProperty {
    std::string syntax = "*";
    bool inherits = true;
    bool has_initial = false;
    std::string initial;
};

using PropertyRegistry = std::unordered_map<std::string, RegisteredProperty>;

/* adds the sheet's valid @property rules (top level, and in @media / @supports / @layer blocks); a
   later rule for the same name replaces an earlier one */
void collect_registered(const StyleSheet &sheet, PropertyRegistry &out);

/* @function (css-mixins-1): a custom function's parameters, its local custom properties and its result,
   all as text. A call `--name(args)` is replaced by the result with var() of the parameters and locals
   resolved; the caller's custom properties are visible too. */
struct CustomFunction {
    struct Param {
        std::string name, type, def; /* type: a syntax like "<length>" or empty; def: the default, if has_def */
        bool has_def = false;
    };
    std::vector<Param> params;
    std::string returns;                                   /* the return syntax, or empty */
    std::vector<std::pair<std::string, std::string>> locals; /* --name: value, in order */
    std::string result;
    bool has_result = false;
};
using FunctionRegistry = std::unordered_map<std::string, CustomFunction>;

/* adds the sheet's @function rules (at top level and in @media / @supports / @layer blocks that apply);
   inside a function's body, the declarations of @media / @supports rules that apply count, in order.
   Without conditions every conditional rule applies. */
void collect_functions(const StyleSheet &sheet, FunctionRegistry &out, const RuleConditions &conditions = {});

/* is the syntax string (without quotes) one we understand? */
bool syntax_valid(std::string_view syntax);
/* does a value's text match the syntax? */
bool syntax_matches(std::string_view syntax, std::string_view value);

/* the single data type a syntax names, when it is just one (e.g. "length" for "<length>"); else empty */
std::string_view syntax_single_type(std::string_view syntax);

/* applies registrations to an element's custom properties: `cascaded` are its own declarations
   (raw text), `parent` the parent's computed map, `values` the computed map so far (unregistered
   rules: inherited and overridden, var() resolved). Returns true if it changed `values`. */
bool apply_registrations(const PropertyRegistry &registry, const std::map<std::string, std::string> &cascaded,
                         const std::map<std::string, std::string> *parent, std::map<std::string, std::string> &values);

/* does any registration change what plain inheritance gives? (a property that doesn't inherit,
   or has an initial value) */
bool registry_matters(const PropertyRegistry &registry);

} // namespace veyra::css

/* var() substitution (css-variables-1): custom properties resolved against their parent's,
 * and var() references in a value's text replaced by theirs. Works on text, then the value
 * is parsed again, as the spec says (a value with var() is only valid after substitution). */
#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>

namespace veyra::css {

using VarLookup = std::function<const std::string *(std::string_view name)>;

/* text with every var() replaced; false when one has no value and no fallback (the value is
   then invalid at computed-value time) */
bool substitute_vars(std::string_view text, const VarLookup &lookup, std::string &out, int depth = 0);

/* The computed custom properties: the parent's (they inherit), overridden by the cascaded
   ones, with var() in them resolved. Cycles and unresolvable references drop the property
   (guaranteed-invalid). `inherit` takes the parent's, `initial` drops it. */
std::map<std::string, std::string> resolve_custom_properties(const std::map<std::string, std::string> &cascaded,
                                                             const std::map<std::string, std::string> *parent);

bool contains_var(std::string_view text);

struct CustomFunction;
/* text with every custom function call (`--name(args)`, @function) replaced by its result; false when
   a call names no function, misses an argument without default, or a value does not match its type */
bool substitute_functions(std::string_view text, const std::unordered_map<std::string, CustomFunction> &functions,
                          const VarLookup &lookup, std::string &out, int depth = 0);
/* does text call a dashed (custom) function? */
bool contains_function_call(std::string_view text);

} // namespace veyra::css

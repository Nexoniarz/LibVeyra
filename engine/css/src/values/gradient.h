/* Validating gradient functions: see gradient.cc */
#pragma once

#include "consume.h"
#include <string_view>

namespace veyra::css {

/* `in` is the inside of the function's parentheses */
bool valid_gradient(std::string_view name, Stream in, const Context &c);

} // namespace veyra::css

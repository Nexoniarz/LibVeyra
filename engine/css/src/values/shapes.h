/* Shape grammars: see shapes.cc */
#pragma once

#include "consume.h"
#include <string_view>

namespace veyra::css {

bool valid_path_data(std::string_view d);
/* rect(), xywh(), shape(): `in` is the inside of the parentheses */
Maybe shape_function(std::string_view name, Stream in, const Context &c, std::string_view source);
/* ray(): position parses what follows `at` */
Maybe ray_function(Stream in, const Context &c, bool (*position)(Stream &, const Context &), std::string_view source);

} // namespace veyra::css

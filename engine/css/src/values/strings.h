/* ASCII helpers: CSS keywords and names compare ASCII case-insensitively. */
#pragma once

#include <string_view>

namespace veyra::css {

constexpr char ascii_lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c | 0x20) : c; }

/* b must be lowercase */
constexpr bool equal_ignoring_ascii_case(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++)
        if (ascii_lower(a[i]) != b[i])
            return false;
    return true;
}

} // namespace veyra::css

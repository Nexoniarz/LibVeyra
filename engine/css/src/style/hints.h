/* Presentational hints: what HTML attributes like bgcolor, width, align,
 * <font color> and <table border> say about style, as declarations in the
 * cascade's AuthorPresentationalHint origin (css-cascade-5 6.1).
 *
 * Ours, from the HTML Standard's Rendering section (15.3 "Non-replaced
 * elements", 15.4 "Replaced elements", 15.5 "Widgets" where they map
 * attributes) and its parsing rules (2.3.4.4 dimension values, 2.3.6
 * legacy colour values, 4.3.2 legacy font sizes). Blink's are spread over
 * its LGPL HTML element classes. The old layout's
 * engine/layout/src/quirks/presentational.c is the list kept up with. */
#pragma once

#include <aperture/doc/doc.h>

#include <optional>
#include <string>
#include <string_view>

namespace aperture::css {

/* el's hints as declaration text ("background-color: #ff0000; width: 50%"),
   empty when it has none */
std::string presentational_hints(const ap_node *el);

/* HTML's "rules for parsing a legacy colour value": a #rrggbb, or nullopt */
std::optional<std::string> legacy_color(std::string_view value);

/* HTML's "rules for parsing dimension values": "12px" or "50%", or nullopt;
   nonzero: zero is an error too ("rules for parsing nonzero dimension values") */
std::optional<std::string> legacy_dimension(std::string_view value, bool nonzero = false);

} // namespace aperture::css

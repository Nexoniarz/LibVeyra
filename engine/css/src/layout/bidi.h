/* Unicode bidirectional ordering (UAX #9), the parts a line of CSS text needs: character
   classes, implicit level resolution (rules W1-W7, N1-N2, I1-I2) and visual reordering (L2).
   Explicit embeddings and isolates are not resolved by the algorithm here: layout maps
   unicode-bidi and direction onto the base level and per-item overrides instead. */
#pragma once

#include <cstdint>
#include <vector>

namespace veyra::css {

enum class BidiClass : uint8_t { L, R, AL, EN, AN, ES, ET, CS, WS, ON, NSM, B };

BidiClass bidi_class(uint32_t cp);

/* Resolves embedding levels for one paragraph (or line) of classes at the given base level (0 ltr, 1 rtl).
   `force` >= 0 overrides every level (unicode-bidi: bidi-override). */
std::vector<uint8_t> bidi_levels(const std::vector<BidiClass> &classes, uint8_t base);

/* L2: the visual order of items given their levels: result[i] is the logical index shown i-th from the left. */
std::vector<size_t> bidi_visual_order(const std::vector<uint8_t> &levels);

/* true if the code point belongs to a right-to-left script (Hebrew, Arabic, Syriac, Thaana, NKo...) */
bool bidi_is_rtl_char(uint32_t cp);

} // namespace veyra::css

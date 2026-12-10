/* Unicode bidirectional ordering (UAX #9): character classes, explicit levels (X1-X10: embeddings,
   overrides and isolates, with isolating run sequences), implicit resolution (W1-W7, N1-N2, I1-I2) and
   visual reordering (L2). Layout maps unicode-bidi on inline boxes onto the matching explicit classes
   (isolate -> LRI/RLI ... PDI, embed -> LRE/RLE ... PDF, bidi-override -> LRO/RLO ... PDF,
   plaintext -> FSI ... PDI), and bracket pairs (N0) when the code points are given. */
#pragma once

#include <cstdint>
#include <vector>

namespace veyra::css {

enum class BidiClass : uint8_t { L, R, AL, EN, AN, ES, ET, CS, WS, ON, NSM, B, BN, LRE, RLE, LRO, RLO, PDF, LRI, RLI, FSI, PDI };

BidiClass bidi_class(uint32_t cp);

/* Resolves embedding levels for one paragraph (or line) of classes at the given base level (0 ltr, 1 rtl).
   Explicit formatting classes (and BN) get the level of the character before them. */
std::vector<uint8_t> bidi_levels(const std::vector<BidiClass> &classes, uint8_t base,
                                 const std::vector<uint32_t> *code_points = nullptr);

/* L2: the visual order of items given their levels: result[i] is the logical index shown i-th from the left. */
std::vector<size_t> bidi_visual_order(const std::vector<uint8_t> &levels);

/* true if the code point belongs to a right-to-left script (Hebrew, Arabic, Syriac, Thaana, NKo...) */
bool bidi_is_rtl_char(uint32_t cp);

} // namespace veyra::css

/* Line breaking (UAX #14, Unicode 16): the Line_Break class of each code point (from the UCD,
 * linebreak.gen.inc) and the rules LB1-LB31 that say where a line may or must break.
 *
 * Tailored as css-text-3 asks: line-break: strict treats CJ as NS (no break before small kana), normal and
 * loose as ID; word-break: break-all lets letters and digits break like ideographs, keep-all keeps
 * ideographs together. Thai, Lao, Khmer and Myanmar (SA) break between dictionary words (dictionary.h).
 * Not done: Extended_Pictographic in LB30b beyond the emoji base / modifier pair. */
#pragma once

#include <cstdint>
#include <vector>

namespace veyra::css {

enum class LB : uint8_t {
    AI, AK, AL, AP, AS, B2, BA, BB, BK, CB, CJ, CL, CM, CP, CR, EB, EM, EX, GL, H2, H3, HL, HY, ID, IN, IS,
    JL, JT, JV, LF, NL, NS, NU, OP, PO, PR, QU, RI, SA, SG, SP, SY, VF, VI, WJ, XX, ZW, ZWJ,
};

LB line_break_class(uint32_t cp);
bool east_asian_wide(uint32_t cp); /* East Asian Width F, W or H */

struct LineBreakOptions {
    enum class Strictness : uint8_t { Loose, Normal, Strict, Anywhere } strictness = Strictness::Normal;
    enum class Words : uint8_t { Normal, BreakAll, KeepAll } words = Words::Normal;
};

enum class BreakKind : uint8_t { None, Allowed, Mandatory };

/* out[i] is the opportunity before code point i (out[0], before the first, is None; the end of the text,
   which always ends a line, is not included) */
void line_break_opportunities(const std::vector<uint32_t> &cps, const LineBreakOptions &options, std::vector<BreakKind> &out);

} // namespace veyra::css

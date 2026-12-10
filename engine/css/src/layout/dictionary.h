/* Word segmentation for scripts written without spaces (Thai, Lao, Khmer, Myanmar), from ICU's word lists,
 * and hyphenation by Liang's algorithm over TeX patterns (American English built in; hosts add others).
 *
 * Segmentation picks, by dynamic programming, the split of a run into dictionary words that leaves the fewest
 * characters in no word, then uses the fewest words (unknown characters stay together, with their marks). A
 * script's list is decoded the first time its text is seen. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace veyra::css {

/* which script broken by dictionary the code point belongs to: 1 Thai, 2 Lao, 3 Khmer, 4 Myanmar; 0 none */
int dictionary_script(uint32_t cp);

/* word starts inside a run of code points of one such script: starts[i] is true when a word begins at i
   (i > 0). False when the run's script has no dictionary. */
bool dictionary_breaks(const uint32_t *cps, size_t n, std::vector<bool> &starts);

/* Hyphenation patterns for a language (a BCP 47 tag such as "de" or "en-gb", compared case-insensitively):
   `patterns` in TeX form separated by white space ("a1b", ".ab4c"), `exceptions` hyphenated words
   ("ta-ble"). Replaces earlier ones for the tag. "en-us" (also used for "en") is built in. */
void add_hyphenation_patterns(std::string_view lang, std::string_view patterns, std::string_view exceptions,
                              int left_min = 2, int right_min = 3);

/* where a word (lowercase letters, as code points) may be hyphenated: positions k such that a hyphen may go
   between word[k-1] and word[k]. Empty when the language has no patterns. */
std::vector<size_t> hyphenation_points(const std::u32string &word, std::string_view lang);

/* has the language patterns (it, or its primary subtag)? */
bool can_hyphenate(std::string_view lang);

} // namespace veyra::css

/* What a stylesheet asks its host to load: @font-face faces and @import sheets. Ours.
 *
 * The engine doesn't fetch anything. The host reads these lists, loads the fonts / sheets
 * (resolving urls against the sheet's own url) and hands imported sheets back with
 * Engine::add_stylesheet in order, before the importing sheet's own rules. */
#pragma once

#include "../parser/rule.h"

#include <string>
#include <vector>

namespace veyra::css {

struct FontFaceSource {
    bool local = false;       /* local("Name") rather than url() */
    std::string location;     /* the url (as written) or the local font's name */
    std::string format;       /* format("woff2"), lowercase; empty if not given */
};

struct FontFaceRule {
    std::string family;
    std::vector<FontFaceSource> sources;
    double weight_min = 400, weight_max = 400;   /* font-weight: 100 900 is a range */
    double stretch_min = 100, stretch_max = 100; /* percent */
    enum class Style { Normal, Italic, Oblique } style = Style::Normal;
    double oblique_min = 14, oblique_max = 14;   /* degrees */
    std::string display = "auto";                /* font-display */
    struct Range { uint32_t first, last; };
    std::vector<Range> unicode_ranges;           /* empty: every code point */
    double size_adjust = 1, ascent_override = -1, descent_override = -1, line_gap_override = -1; /* -1: normal */
    std::string feature_settings;                /* font-feature-settings text */
};

struct ImportRule {
    std::string url;      /* as written */
    std::string media;    /* the media query list ("" for all) */
    std::string supports; /* supports(...) condition text */
    bool layered = false;
    std::string layer;    /* dotted name, "" for an anonymous layer */
};

/* in source order, including those inside @media/@supports/@layer blocks (the host doesn't know whether
   the condition holds; a face that never matches costs nothing until used) */
std::vector<FontFaceRule> collect_font_faces(const StyleSheet &sheet);
std::vector<ImportRule> collect_imports(const StyleSheet &sheet);

/* whether a code point is in a face's unicode-range */
bool face_covers(const FontFaceRule &face, uint32_t code_point);

} // namespace veyra::css

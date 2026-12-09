/* See resources.h */
#include "resources.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace veyra::css {

namespace {

std::string lower(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) a++;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) b--;
    return std::string(s.substr(a, b - a));
}

std::string unquote(std::string s)
{
    s = trim(s);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) s = s.substr(1, s.size() - 2);
    return s;
}

/* split on top-level commas */
std::vector<std::string> split_commas(const std::string &s)
{
    std::vector<std::string> out;
    int depth = 0;
    char quote = 0;
    std::string cur;
    for (char c : s) {
        if (quote) { cur.push_back(c); if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; cur.push_back(c); continue; }
        if (c == '(') depth++;
        if (c == ')') depth--;
        if (c == ',' && depth == 0) { out.push_back(trim(cur)); cur.clear(); continue; }
        cur.push_back(c);
    }
    if (!trim(cur).empty()) out.push_back(trim(cur));
    return out;
}

/* the text inside `name( ... )` found in s, "" if absent */
std::string function_arg(const std::string &s, const std::string &name, size_t from = 0)
{
    std::string l = lower(s);
    size_t p = l.find(name + "(", from);
    if (p == std::string::npos) return "";
    size_t st = p + name.size() + 1, depth = 1, i = st;
    char quote = 0;
    for (; i < s.size(); i++) {
        char c = s[i];
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(') depth++;
        else if (c == ')' && --depth == 0) break;
    }
    return trim(s.substr(st, i - st));
}

void numbers(const std::string &s, double &lo, double &hi)
{
    const char *p = s.c_str();
    char *e;
    double a = std::strtod(p, &e);
    if (e == p) return;
    lo = hi = a;
    p = e;
    double b = std::strtod(p, &e);
    if (e != p) hi = b;
}

void collect_faces(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, std::vector<FontFaceRule> &out)
{
    for (const auto &rp : rules) {
        const Rule &r = *rp;
        if (r.type == RuleType::Media || r.type == RuleType::Supports || r.type == RuleType::LayerBlock) {
            collect_faces(sheet, r.children, out);
            continue;
        }
        if (r.type != RuleType::FontFace) continue;
        FontFaceRule f;
        bool has_family = false;
        for (const Declaration &d : r.declarations) {
            std::string name = lower(std::string(d.name));
            std::string v = trim(sheet.text(d.value));
            if (name == "font-family") {
                f.family = unquote(v);
                has_family = !f.family.empty();
            } else if (name == "src") {
                for (const std::string &item : split_commas(v)) {
                    FontFaceSource s;
                    std::string l = lower(item);
                    if (l.rfind("local(", 0) == 0) { s.local = true; s.location = unquote(function_arg(item, "local")); }
                    else if (l.rfind("url(", 0) == 0) s.location = unquote(function_arg(item, "url"));
                    else continue;
                    s.format = lower(unquote(function_arg(item, "format")));
                    f.sources.push_back(std::move(s));
                }
            } else if (name == "font-weight") {
                std::string l = lower(v);
                if (l == "normal") f.weight_min = f.weight_max = 400;
                else if (l == "bold") f.weight_min = f.weight_max = 700;
                else numbers(l, f.weight_min, f.weight_max);
            } else if (name == "font-stretch") {
                std::string l = lower(v);
                for (size_t d; (d = l.find('%')) != std::string::npos;) l.replace(d, 1, " ");
                numbers(l, f.stretch_min, f.stretch_max);
            } else if (name == "font-style") {
                std::string l = lower(v);
                if (l.rfind("italic", 0) == 0) f.style = FontFaceRule::Style::Italic;
                else if (l.rfind("oblique", 0) == 0) {
                    f.style = FontFaceRule::Style::Oblique;
                    std::string angles = l.substr(7);
                    for (size_t d; (d = angles.find("deg")) != std::string::npos;) angles.replace(d, 3, " ");
                    numbers(angles, f.oblique_min, f.oblique_max);
                }
            } else if (name == "font-display") {
                f.display = lower(v);
            } else if (name == "unicode-range") {
                for (const std::string &item : split_commas(v)) {
                    if (item.size() < 3 || (item[0] != 'U' && item[0] != 'u') || item[1] != '+') continue;
                    std::string body = item.substr(2);
                    FontFaceRule::Range rg { 0, 0 };
                    size_t dash = body.find('-');
                    if (body.find('?') != std::string::npos) {
                        std::string lo = body, hi = body;
                        std::replace(lo.begin(), lo.end(), '?', '0');
                        std::replace(hi.begin(), hi.end(), '?', 'F');
                        rg = { static_cast<uint32_t>(std::strtoul(lo.c_str(), nullptr, 16)), static_cast<uint32_t>(std::strtoul(hi.c_str(), nullptr, 16)) };
                    } else if (dash != std::string::npos) {
                        rg = { static_cast<uint32_t>(std::strtoul(body.substr(0, dash).c_str(), nullptr, 16)),
                               static_cast<uint32_t>(std::strtoul(body.substr(dash + 1).c_str(), nullptr, 16)) };
                    } else {
                        rg.first = rg.last = static_cast<uint32_t>(std::strtoul(body.c_str(), nullptr, 16));
                    }
                    f.unicode_ranges.push_back(rg);
                }
            } else if (name == "size-adjust") {
                f.size_adjust = std::atof(v.c_str()) / 100;
            } else if (name == "ascent-override" || name == "descent-override" || name == "line-gap-override") {
                double x = lower(v) == "normal" ? -1 : std::atof(v.c_str()) / 100;
                (name[0] == 'a' ? f.ascent_override : name[0] == 'd' ? f.descent_override : f.line_gap_override) = x;
            } else if (name == "font-feature-settings") {
                f.feature_settings = v;
            }
        }
        if (has_family && !f.sources.empty()) out.push_back(std::move(f));
    }
}

} // namespace

std::vector<FontFaceRule> collect_font_faces(const StyleSheet &sheet)
{
    std::vector<FontFaceRule> out;
    collect_faces(sheet, sheet.rules, out);
    return out;
}

std::vector<ImportRule> collect_imports(const StyleSheet &sheet)
{
    std::vector<ImportRule> out;
    for (const auto &rp : sheet.rules) {
        const Rule &r = *rp;
        if (r.type != RuleType::Import) continue;
        ImportRule i;
        i.url = std::string(r.url);
        i.media = trim(sheet.text(r.prelude));
        i.supports = trim(sheet.text(r.import_supports));
        i.layered = r.import_layer;
        if (r.import_layer && !r.layers.empty()) {
            for (std::string_view part : r.layers[0]) {
                if (!i.layer.empty()) i.layer += '.';
                i.layer += part;
            }
        }
        out.push_back(std::move(i));
    }
    return out;
}

bool face_covers(const FontFaceRule &face, uint32_t cp)
{
    if (face.unicode_ranges.empty()) return true;
    for (const auto &r : face.unicode_ranges)
        if (cp >= r.first && cp <= r.last) return true;
    return false;
}

} // namespace veyra::css

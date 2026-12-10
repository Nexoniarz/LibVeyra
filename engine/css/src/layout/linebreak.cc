/* See linebreak.h. Written from UAX #14 (revision for Unicode 16.0), section 6.1. */
#include "linebreak.h"
#include "dictionary.h"

#include <algorithm>

namespace veyra::css {

namespace {

struct LbRange {
    uint32_t lo, hi;
    LB cls;
};

#include "linebreak.gen.inc"

/* Pi and Pf quotation marks (general category), for LB15a / LB15b */
bool initial_quote(uint32_t c)
{
    return c == 0x00AB || c == 0x2018 || c == 0x201B || c == 0x201C || c == 0x201F || c == 0x2039 || c == 0x2E02 ||
           c == 0x2E04 || c == 0x2E09 || c == 0x2E0C || c == 0x2E1C || c == 0x2E20;
}
bool final_quote(uint32_t c)
{
    return c == 0x00BB || c == 0x2019 || c == 0x201D || c == 0x203A || c == 0x2E03 || c == 0x2E05 || c == 0x2E0A ||
           c == 0x2E0D || c == 0x2E1D || c == 0x2E21;
}

} // namespace

LB line_break_class(uint32_t cp)
{
    size_t lo = 0, hi = sizeof(kLineBreak) / sizeof(kLineBreak[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cp < kLineBreak[mid].lo) hi = mid;
        else if (cp > kLineBreak[mid].hi) lo = mid + 1;
        else return kLineBreak[mid].cls;
    }
    return LB::XX;
}

bool east_asian_wide(uint32_t cp)
{
    size_t lo = 0, hi = sizeof(kEastAsianWide) / sizeof(kEastAsianWide[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cp < kEastAsianWide[mid][0]) hi = mid;
        else if (cp > kEastAsianWide[mid][1]) lo = mid + 1;
        else return true;
    }
    return false;
}

void line_break_opportunities(const std::vector<uint32_t> &cps, const LineBreakOptions &o, std::vector<BreakKind> &out)
{
    const size_t n = cps.size();
    out.assign(n, BreakKind::None);
    if (n < 2) return;
    using S = LineBreakOptions::Strictness;
    if (o.strictness == S::Anywhere) {
        for (size_t i = 1; i < n; i++) out[i] = BreakKind::Allowed;
        return;
    }
    /* LB1 and the CSS tailorings: the resolved class of each code point */
    std::vector<LB> raw(n), c(n);
    std::vector<bool> sa(n, false);
    for (size_t i = 0; i < n; i++) {
        LB k = line_break_class(cps[i]);
        sa[i] = k == LB::SA;
        if (k == LB::AI || k == LB::SG || k == LB::XX || k == LB::SA) k = LB::AL;
        if (k == LB::CJ) k = o.strictness == S::Strict ? LB::NS : LB::ID;
        if (o.words == LineBreakOptions::Words::BreakAll && (k == LB::AL || k == LB::HL || k == LB::NU)) k = LB::ID;
        if (o.words == LineBreakOptions::Words::KeepAll && (k == LB::ID || k == LB::H2 || k == LB::H3 || k == LB::JL ||
                                                            k == LB::JV || k == LB::JT))
            k = LB::AL;
        raw[i] = k;
    }
    /* LB9: a combining mark or ZWJ takes the class of the character it follows (unless that is a break or
       space); LB10: any other one is AL */
    std::vector<bool> absorbed(n, false);
    for (size_t i = 0; i < n; i++) {
        c[i] = raw[i];
        if (raw[i] != LB::CM && raw[i] != LB::ZWJ) continue;
        if (i > 0) {
            LB base = c[i - 1];
            if (base != LB::BK && base != LB::CR && base != LB::LF && base != LB::NL && base != LB::SP && base != LB::ZW) {
                c[i] = base;
                absorbed[i] = true;
                continue;
            }
        }
        c[i] = LB::AL;
    }
    auto is = [](LB x, std::initializer_list<LB> set) { return std::find(set.begin(), set.end(), x) != set.end(); };
    auto wide = [&](size_t i) { return east_asian_wide(cps[i]); };

    for (size_t i = 1; i < n; i++) {
        LB a = c[i - 1], b = c[i];
        BreakKind r = BreakKind::Allowed;
        /* the last non-space before the boundary (for the SP* rules) */
        size_t k = i;
        while (k > 0 && c[k - 1] == LB::SP) k--;
        bool spaces = k < i;
        LB before = k > 0 ? c[k - 1] : LB::SP; /* sot: as if a space */
        size_t before_at = k > 0 ? k - 1 : SIZE_MAX;
        auto decide = [&]() -> BreakKind {
            /* LB4, LB5 */
            if (a == LB::BK) return BreakKind::Mandatory;
            if (a == LB::CR && b == LB::LF) return BreakKind::None;
            if (a == LB::CR || a == LB::LF || a == LB::NL) return BreakKind::Mandatory;
            /* LB6, LB7 */
            if (is(b, { LB::BK, LB::CR, LB::LF, LB::NL, LB::SP, LB::ZW })) return BreakKind::None;
            /* LB8: ZW SP* ÷ */
            if (before == LB::ZW && before_at != SIZE_MAX) return BreakKind::Allowed;
            /* LB8a: ZWJ × */
            if (raw[i - 1] == LB::ZWJ) return BreakKind::None;
            /* LB9: nothing breaks before an absorbed mark */
            if (absorbed[i]) return BreakKind::None;
            /* LB11 */
            if (a == LB::WJ || b == LB::WJ) return BreakKind::None;
            /* LB12, LB12a */
            if (a == LB::GL) return BreakKind::None;
            if (b == LB::GL && !is(a, { LB::SP, LB::BA, LB::HY })) return BreakKind::None;
            /* LB13 */
            if (is(b, { LB::CL, LB::CP, LB::EX, LB::SY })) return BreakKind::None;
            /* LB14: OP SP* × */
            if (before == LB::OP && before_at != SIZE_MAX) return BreakKind::None;
            /* LB15a: (sot|BK|CR|LF|NL|OP|QU|GL|SP|ZW) QU_Pi SP* × */
            if (before == LB::QU && before_at != SIZE_MAX && initial_quote(cps[before_at])) {
                LB pre = before_at > 0 ? c[before_at - 1] : LB::BK;
                if (before_at == 0 || is(pre, { LB::BK, LB::CR, LB::LF, LB::NL, LB::OP, LB::QU, LB::GL, LB::SP, LB::ZW }))
                    return BreakKind::None;
            }
            /* LB15b: × QU_Pf (SP|GL|WJ|CL|QU|CP|EX|IS|SY|BK|CR|LF|NL|ZW|eot) */
            if (b == LB::QU && final_quote(cps[i])) {
                if (i + 1 >= n || is(c[i + 1], { LB::SP, LB::GL, LB::WJ, LB::CL, LB::QU, LB::CP, LB::EX, LB::IS, LB::SY, LB::BK,
                                                 LB::CR, LB::LF, LB::NL, LB::ZW }))
                    return BreakKind::None;
            }
            /* LB15c: SP ÷ IS NU; LB15d: × IS */
            if (b == LB::IS) {
                if (a == LB::SP && i + 1 < n && c[i + 1] == LB::NU) return BreakKind::Allowed;
                return BreakKind::None;
            }
            /* LB16: (CL|CP) SP* × NS */
            if (b == LB::NS && (before == LB::CL || before == LB::CP) && before_at != SIZE_MAX) return BreakKind::None;
            /* LB17: B2 SP* × B2 */
            if (b == LB::B2 && before == LB::B2 && before_at != SIZE_MAX) return BreakKind::None;
            /* LB18: SP ÷ */
            if (a == LB::SP) return BreakKind::Allowed;
            /* LB19: × QU (but not Pi); QU × (but not Pf) — LB19a: an East Asian context around a quotation mark */
            if (b == LB::QU && !initial_quote(cps[i])) return BreakKind::None;
            if (a == LB::QU && !final_quote(cps[i - 1])) return BreakKind::None;
            if (b == LB::QU) {
                if (!wide(i - 1)) return BreakKind::None;
                if (i + 1 >= n || !wide(i + 1)) return BreakKind::None;
            }
            if (a == LB::QU) {
                if (!wide(i)) return BreakKind::None;
                if (i < 2 || !wide(i - 2)) return BreakKind::None;
            }
            /* LB20: ÷ CB, CB ÷ */
            if (a == LB::CB || b == LB::CB) return BreakKind::Allowed;
            /* LB20a: (sot|BK|CR|LF|NL|SP|ZW|CB|GL) (HY|U+2010) × (AL|HL) */
            if ((a == LB::HY || cps[i - 1] == 0x2010) && (b == LB::AL || b == LB::HL)) {
                if (i < 2 || is(c[i - 2], { LB::BK, LB::CR, LB::LF, LB::NL, LB::SP, LB::ZW, LB::CB, LB::GL })) return BreakKind::None;
            }
            /* LB21: × BA, × HY, × NS, BB × */
            if (is(b, { LB::BA, LB::HY, LB::NS }) || a == LB::BB) return BreakKind::None;
            /* LB21a: HL (HY | non-East-Asian BA) × [^HL] */
            if (i >= 2 && c[i - 2] == LB::HL && (a == LB::HY || (a == LB::BA && !wide(i - 1))) && b != LB::HL) return BreakKind::None;
            /* LB21b: SY × HL */
            if (a == LB::SY && b == LB::HL) return BreakKind::None;
            /* LB22: × IN */
            if (b == LB::IN) return BreakKind::None;
            /* LB23, LB23a, LB24 */
            if ((a == LB::AL || a == LB::HL) && b == LB::NU) return BreakKind::None;
            if (a == LB::NU && (b == LB::AL || b == LB::HL)) return BreakKind::None;
            if (a == LB::PR && is(b, { LB::ID, LB::EB, LB::EM })) return BreakKind::None;
            if (is(a, { LB::ID, LB::EB, LB::EM }) && b == LB::PO) return BreakKind::None;
            if ((a == LB::PR || a == LB::PO) && (b == LB::AL || b == LB::HL)) return BreakKind::None;
            if ((a == LB::AL || a == LB::HL) && (b == LB::PR || b == LB::PO)) return BreakKind::None;
            /* LB25: numbers with their prefixes, suffixes and separators */
            {
                /* (PR|PO) × (OP|HY)? NU; (OP|HY) × NU; NU (SY|IS)* × (NU|SY|IS|CL|CP); NU (SY|IS)* (CL|CP)? × (PO|PR) */
                if ((a == LB::PR || a == LB::PO) && b == LB::NU) return BreakKind::None;
                if ((a == LB::PR || a == LB::PO) && (b == LB::OP || b == LB::HY) && i + 1 < n && c[i + 1] == LB::NU) return BreakKind::None;
                if ((a == LB::OP || a == LB::HY) && b == LB::NU) return BreakKind::None;
                size_t j = i; /* back over SY / IS to a number */
                while (j > 0 && (c[j - 1] == LB::SY || c[j - 1] == LB::IS)) j--;
                bool after_number = j > 0 && c[j - 1] == LB::NU;
                if (after_number && is(b, { LB::NU, LB::SY, LB::IS, LB::CL, LB::CP })) return BreakKind::None;
                if (b == LB::PO || b == LB::PR) {
                    size_t m = i;
                    if (m > 0 && (c[m - 1] == LB::CL || c[m - 1] == LB::CP)) m--;
                    while (m > 0 && (c[m - 1] == LB::SY || c[m - 1] == LB::IS)) m--;
                    if (m > 0 && c[m - 1] == LB::NU) return BreakKind::None;
                }
            }
            /* LB26, LB27: Korean syllable blocks */
            if (a == LB::JL && is(b, { LB::JL, LB::JV, LB::H2, LB::H3 })) return BreakKind::None;
            if ((a == LB::JV || a == LB::H2) && (b == LB::JV || b == LB::JT)) return BreakKind::None;
            if ((a == LB::JT || a == LB::H3) && b == LB::JT) return BreakKind::None;
            if (is(a, { LB::JL, LB::JV, LB::JT, LB::H2, LB::H3 }) && b == LB::PO) return BreakKind::None;
            if (a == LB::PR && is(b, { LB::JL, LB::JV, LB::JT, LB::H2, LB::H3 })) return BreakKind::None;
            /* LB28: (AL|HL) × (AL|HL) */
            if ((a == LB::AL || a == LB::HL) && (b == LB::AL || b == LB::HL)) return BreakKind::None;
            /* LB28a: Brahmic orthographic syllables */
            {
                auto aks = [&](size_t x) { return c[x] == LB::AK || c[x] == LB::AS || cps[x] == 0x25CC; };
                if (a == LB::AP && aks(i)) return BreakKind::None;
                if (aks(i - 1) && (b == LB::VF || b == LB::VI)) return BreakKind::None;
                if (i >= 2 && aks(i - 2) && a == LB::VI && (c[i] == LB::AK || cps[i] == 0x25CC)) return BreakKind::None;
                if (aks(i - 1) && aks(i) && i + 1 < n && c[i + 1] == LB::VF) return BreakKind::None;
            }
            /* LB29: IS × (AL|HL) */
            if (a == LB::IS && (b == LB::AL || b == LB::HL)) return BreakKind::None;
            /* LB30: (AL|HL|NU) × OP and CP × (AL|HL|NU), not for East Asian brackets */
            if (is(a, { LB::AL, LB::HL, LB::NU }) && b == LB::OP && !wide(i)) return BreakKind::None;
            if (a == LB::CP && is(b, { LB::AL, LB::HL, LB::NU }) && !wide(i - 1)) return BreakKind::None;
            /* LB30a: regional indicators pair up */
            if (a == LB::RI && b == LB::RI) {
                size_t m = i, count = 0;
                while (m > 0 && c[m - 1] == LB::RI) { m--; count++; }
                return count % 2 ? BreakKind::None : BreakKind::Allowed;
            }
            /* LB30b: EB × EM */
            if (a == LB::EB && b == LB::EM) return BreakKind::None;
            /* LB31 */
            return BreakKind::Allowed;
        };
        r = decide();
        (void)spaces;
        out[i] = r;
    }
    /* South East Asian scripts break between dictionary words */
    for (size_t i = 0; i < n;) {
        int script = sa[i] ? dictionary_script(cps[i]) : 0;
        if (!script) { i++; continue; }
        size_t j = i + 1;
        while (j < n && sa[j] && dictionary_script(cps[j]) == script) j++;
        std::vector<bool> starts;
        if (j - i > 1 && dictionary_breaks(cps.data() + i, j - i, starts))
            for (size_t k = 1; k < j - i; k++)
                if (starts[k] && out[i + k] == BreakKind::None) out[i + k] = BreakKind::Allowed;
        i = j;
    }
}

} // namespace veyra::css

#include "bidi.h"

#include <algorithm>

namespace veyra::css {

bool bidi_is_rtl_char(uint32_t c)
{
    return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF) ||
           (c >= 0x10800 && c <= 0x10FFF) || (c >= 0x1E800 && c <= 0x1EFFF) || c == 0x200F || c == 0x202E;
}

BidiClass bidi_class(uint32_t c)
{
    switch (c) {
    case 0x202A: return BidiClass::LRE;
    case 0x202B: return BidiClass::RLE;
    case 0x202C: return BidiClass::PDF;
    case 0x202D: return BidiClass::LRO;
    case 0x202E: return BidiClass::RLO;
    case 0x2066: return BidiClass::LRI;
    case 0x2067: return BidiClass::RLI;
    case 0x2068: return BidiClass::FSI;
    case 0x2069: return BidiClass::PDI;
    case 0x200E: return BidiClass::L;
    case 0x200F: return BidiClass::R;
    case 0x061C: return BidiClass::AL;
    case 0x200B: case 0x200C: case 0x200D: case 0x2060: case 0xFEFF: case 0x00AD: return BidiClass::BN;
    default: break;
    }
    if (c == '\n' || c == '\r' || c == 0x2029) return BidiClass::B;
    if (c == ' ' || c == '\t' || c == 0x00A0 || c == 0x3000 || (c >= 0x2000 && c <= 0x200A) || c == 0x2028) return BidiClass::WS;
    if (c >= '0' && c <= '9') return BidiClass::EN;
    if (c >= 0x06F0 && c <= 0x06F9) return BidiClass::EN;
    if ((c >= 0x0660 && c <= 0x0669) || c == 0x066B || c == 0x066C) return BidiClass::AN;
    if (c == '+' || c == '-') return BidiClass::ES;
    if (c == '#' || c == '$' || c == '%' || (c >= 0x00A2 && c <= 0x00A5) || c == 0x00B0 || c == 0x00B1 || (c >= 0x20A0 && c <= 0x20CF))
        return BidiClass::ET;
    if (c == ',' || c == '.' || c == '/' || c == ':' || c == 0x00A0) return BidiClass::CS;
    if ((c >= 0x0300 && c <= 0x036F) || (c >= 0x0591 && c <= 0x05BD) || (c >= 0x064B && c <= 0x065F) || c == 0x0670 ||
        (c >= 0x06D6 && c <= 0x06DC) || (c >= 0x200B && c <= 0x200D))
        return BidiClass::NSM;
    if ((c >= 0x0600 && c <= 0x07BF) || (c >= 0x0860 && c <= 0x08FF) || (c >= 0xFB50 && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF))
        return BidiClass::AL;
    if (bidi_is_rtl_char(c)) return BidiClass::R;
    if (c < 0x80) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return BidiClass::L;
        return BidiClass::ON;
    }
    /* punctuation, symbols and arrows are neutral; everything else is a left-to-right letter */
    if ((c >= 0x2010 && c <= 0x2027) || (c >= 0x2030 && c <= 0x205E) || (c >= 0x2190 && c <= 0x2BFF) || (c >= 0x3001 && c <= 0x3003) ||
        (c >= 0x00A1 && c <= 0x00BF) || c == 0x00D7 || c == 0x00F7 || (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0x1F000 && c <= 0x1FAFF))
        return BidiClass::ON;
    return BidiClass::L;
}

namespace {

using C = BidiClass;

bool strong(C c) { return c == C::L || c == C::R || c == C::AL; }

/* Bidi_Paired_Bracket: the closing bracket of an opening one (0 if none), and the reverse */
uint32_t closing_of(uint32_t c)
{
    switch (c) {
    case '(': return ')';
    case '[': return ']';
    case '{': return '}';
    case 0x0F3A: return 0x0F3B;
    case 0x0F3C: return 0x0F3D;
    case 0x169B: return 0x169C;
    case 0x2045: return 0x2046;
    case 0x207D: return 0x207E;
    case 0x208D: return 0x208E;
    case 0x2329: return 0x232A;
    case 0x29FC: return 0x29FD;
    case 0xFF08: return 0xFF09;
    case 0xFF3B: return 0xFF3D;
    case 0xFF5B: return 0xFF5D;
    case 0xFF5F: return 0xFF60;
    case 0xFF62: return 0xFF63;
    default: break;
    }
    auto pair_range = [&](uint32_t lo, uint32_t hi) { return c >= lo && c <= hi && (c - lo) % 2 == 0; };
    if (pair_range(0x2308, 0x230B) || pair_range(0x2768, 0x2775) || pair_range(0x27C5, 0x27C6) || pair_range(0x27E6, 0x27EF) ||
        pair_range(0x2983, 0x2998) || pair_range(0x29D8, 0x29DB) || pair_range(0x2E22, 0x2E29) || pair_range(0x3008, 0x3011) ||
        pair_range(0x3014, 0x301B) || pair_range(0xFE59, 0xFE5E))
        return c + 1;
    return 0;
}
/* canonical equivalents compare equal: U+2329/232A and U+3008/3009 */
uint32_t bracket_key(uint32_t c) { return c == 0x2329 ? 0x3008 : c == 0x232A ? 0x3009 : c; }
bool is_closing(uint32_t c) { return c > 2 && (closing_of(c - 1) == c || closing_of(c - 2) == c); }
bool isolate_initiator(C c) { return c == C::LRI || c == C::RLI || c == C::FSI; }
bool removed(C c) { return c == C::LRE || c == C::RLE || c == C::LRO || c == C::RLO || c == C::PDF || c == C::BN; }

/* W1-W7, N1-N2, I1-I2 over one isolating run sequence: `t` its classes (isolate initiators and PDI count as
   neutrals), `level` its embedding level, `sos` / `eos` the directions at its ends */
void resolve_sequence(std::vector<C> &t, std::vector<uint8_t> &out, uint8_t level, C sos, C eos, const std::vector<uint32_t> &cp)
{
    const size_t n = t.size();
    auto neutral = [](C c) { return c == C::ON || c == C::WS || c == C::B || isolate_initiator(c) || c == C::PDI; };
    /* W1: a mark takes the class of what precedes it (sos at the start; ON after an isolate initiator or PDI) */
    for (size_t i = 0; i < n; i++)
        if (t[i] == C::NSM)
            t[i] = !i ? sos : (isolate_initiator(t[i - 1]) || t[i - 1] == C::PDI) ? C::ON : t[i - 1];
    /* W2: EN after AL becomes AN; W3: AL becomes R */
    {
        C last = sos;
        for (size_t i = 0; i < n; i++) {
            if (strong(t[i])) last = t[i];
            else if (t[i] == C::EN && last == C::AL) t[i] = C::AN;
        }
        for (C &c : t) if (c == C::AL) c = C::R;
    }
    /* W4: a single separator between two numbers of the same kind joins them */
    for (size_t i = 1; i + 1 < n; i++) {
        if (t[i] == C::ES && t[i - 1] == C::EN && t[i + 1] == C::EN) t[i] = C::EN;
        else if (t[i] == C::CS && t[i - 1] == C::EN && t[i + 1] == C::EN) t[i] = C::EN;
        else if (t[i] == C::CS && t[i - 1] == C::AN && t[i + 1] == C::AN) t[i] = C::AN;
    }
    /* W5: terminators next to EN become EN */
    for (size_t i = 0; i < n; i++) {
        if (t[i] != C::ET) continue;
        size_t j = i;
        while (j < n && t[j] == C::ET) j++;
        bool en = (i > 0 && t[i - 1] == C::EN) || (j < n && t[j] == C::EN);
        if (en) for (size_t k = i; k < j; k++) t[k] = C::EN;
        i = j - 1;
    }
    /* W6: remaining separators and terminators are neutral */
    for (C &c : t) if (c == C::ES || c == C::ET || c == C::CS) c = C::ON;
    /* W7: EN after L (the last strong) becomes L */
    {
        C last = sos;
        for (size_t i = 0; i < n; i++) {
            if (t[i] == C::L || t[i] == C::R) last = t[i];
            else if (t[i] == C::EN && last == C::L) t[i] = C::L;
        }
    }
    auto dir = [](C c) { return c == C::L ? C::L : C::R; };
    C embedding = level % 2 ? C::R : C::L;
    /* N0: paired brackets (BD16) take the embedding direction when they enclose a strong type of it, else the
       opposite direction when they enclose that and the context before them agrees */
    if (!cp.empty()) {
        struct Open { uint32_t close; size_t at; };
        std::vector<Open> stack;
        std::vector<std::pair<size_t, size_t>> pairs;
        for (size_t i = 0; i < n; i++) {
            if (t[i] != C::ON || !cp[i]) continue;
            if (uint32_t cl = closing_of(cp[i])) {
                if (stack.size() == 63) break;
                stack.push_back({ bracket_key(cl), i });
            } else if (is_closing(cp[i])) {
                for (size_t k = stack.size(); k-- > 0;)
                    if (stack[k].close == bracket_key(cp[i])) {
                        pairs.push_back({ stack[k].at, i });
                        stack.resize(k);
                        break;
                    }
            }
        }
        std::sort(pairs.begin(), pairs.end());
        auto strong_dir = [](C c) -> int { return c == C::L ? 0 : (c == C::R || c == C::EN || c == C::AN) ? 1 : -1; };
        int e = level % 2;
        for (auto [o, cl] : pairs) {
            bool same = false, other = false;
            for (size_t k = o + 1; k < cl; k++) {
                int d = strong_dir(t[k]);
                if (d == e) same = true;
                else if (d >= 0) other = true;
            }
            C set = C::ON;
            if (same) set = e ? C::R : C::L;
            else if (other) {
                int before = sos == C::R ? 1 : 0;
                for (size_t k = o; k-- > 0;)
                    if (int d = strong_dir(t[k]); d >= 0) { before = d; break; }
                set = before != e ? (e ? C::L : C::R) : (e ? C::R : C::L);
            }
            if (set != C::ON) { t[o] = set; t[cl] = set; }
        }
    }
    /* N1/N2: a run of neutrals takes the direction both neighbours agree on (numbers count as R), else the
       embedding direction */
    for (size_t i = 0; i < n; i++) {
        if (!neutral(t[i])) continue;
        size_t j = i;
        while (j < n && neutral(t[j])) j++;
        C before = i ? dir(t[i - 1]) : sos;
        C after = j < n ? dir(t[j]) : eos;
        C fill = before == after ? before : embedding;
        for (size_t k = i; k < j; k++) t[k] = fill;
        i = j - 1;
    }
    /* I1/I2 */
    out.resize(n);
    for (size_t i = 0; i < n; i++) {
        uint8_t l = level;
        if (l % 2 == 0) { if (t[i] == C::R) l += 1; else if (t[i] == C::AN || t[i] == C::EN) l += 2; }
        else if (t[i] == C::L || t[i] == C::EN || t[i] == C::AN) l += 1;
        out[i] = l;
    }
}

} // namespace

std::vector<uint8_t> bidi_levels(const std::vector<BidiClass> &in, uint8_t base, const std::vector<uint32_t> *code_points)
{
    const size_t n = in.size();
    std::vector<uint8_t> levels(n, base);
    std::vector<C> t = in;
    if (!n) return levels;

    /* BD9: each isolate initiator's matching PDI */
    std::vector<size_t> match(n, SIZE_MAX);
    {
        std::vector<size_t> open;
        for (size_t i = 0; i < n; i++) {
            if (isolate_initiator(in[i])) open.push_back(i);
            else if (in[i] == C::PDI && !open.empty()) { match[open.back()] = i; open.pop_back(); }
            else if (in[i] == C::B) open.clear();
        }
    }
    /* P2/P3 for FSI: the first strong class up to the matching PDI, skipping nested isolates */
    auto first_strong_rtl = [&](size_t from, size_t to) {
        for (size_t k = from; k < to && k < n; k++) {
            if (isolate_initiator(in[k])) { if (match[k] == SIZE_MAX) return false; k = match[k]; continue; }
            if (in[k] == C::L) return false;
            if (in[k] == C::R || in[k] == C::AL) return true;
        }
        return false;
    };

    /* X1-X8: the directional status stack */
    struct Status { uint8_t level; int8_t over; bool isolate; }; /* over: -1 none, 0 L, 1 R */
    std::vector<Status> stack { { base, -1, false } };
    int overflow_isolates = 0, overflow_embeddings = 0, valid_isolates = 0;
    auto odd_above = [](uint8_t l) { return uint8_t((l + 1) | 1); };
    auto even_above = [](uint8_t l) { return uint8_t((l + 2) & ~1); };
    for (size_t i = 0; i < n; i++) {
        C c = in[i];
        const Status &top = stack.back();
        switch (c) {
        case C::RLE: case C::LRE: case C::RLO: case C::LRO: {
            levels[i] = top.level;
            uint8_t nl = (c == C::RLE || c == C::RLO) ? odd_above(top.level) : even_above(top.level);
            if (nl <= 125 && !overflow_isolates && !overflow_embeddings)
                stack.push_back({ nl, int8_t(c == C::RLO ? 1 : c == C::LRO ? 0 : -1), false });
            else if (!overflow_isolates) overflow_embeddings++;
            break;
        }
        case C::RLI: case C::LRI: case C::FSI: {
            levels[i] = top.level;
            if (top.over >= 0) t[i] = top.over ? C::R : C::L;
            bool rtl = c == C::RLI || (c == C::FSI && first_strong_rtl(i + 1, match[i] == SIZE_MAX ? n : match[i]));
            uint8_t nl = rtl ? odd_above(top.level) : even_above(top.level);
            if (nl <= 125 && !overflow_isolates && !overflow_embeddings) {
                valid_isolates++;
                stack.push_back({ nl, -1, true });
            } else {
                overflow_isolates++;
            }
            break;
        }
        case C::PDI:
            if (overflow_isolates) overflow_isolates--;
            else if (valid_isolates) {
                overflow_embeddings = 0;
                while (!stack.back().isolate) stack.pop_back();
                stack.pop_back();
                valid_isolates--;
            }
            levels[i] = stack.back().level;
            if (stack.back().over >= 0) t[i] = stack.back().over ? C::R : C::L;
            break;
        case C::PDF:
            levels[i] = top.level;
            if (overflow_isolates) {}
            else if (overflow_embeddings) overflow_embeddings--;
            else if (!top.isolate && stack.size() >= 2) stack.pop_back();
            break;
        case C::B:
            levels[i] = base;
            break;
        case C::BN:
            levels[i] = top.level;
            break;
        default:
            levels[i] = top.level;
            if (top.over >= 0) t[i] = top.over ? C::R : C::L;
            break;
        }
    }

    /* X9: embedding controls and BN drop out; X10: level runs joined into isolating run sequences */
    std::vector<size_t> kept;
    for (size_t i = 0; i < n; i++) if (!removed(in[i])) kept.push_back(i);
    std::vector<std::vector<size_t>> runs; /* indices into the text */
    for (size_t k = 0; k < kept.size(); k++) {
        if (k == 0 || levels[kept[k]] != levels[kept[k - 1]]) runs.emplace_back();
        runs.back().push_back(kept[k]);
    }
    std::vector<size_t> run_of(n, SIZE_MAX);
    for (size_t r = 0; r < runs.size(); r++) run_of[runs[r].front()] = r;
    std::vector<bool> is_matched_pdi(n, false);
    for (size_t i = 0; i < n; i++) if (match[i] != SIZE_MAX) is_matched_pdi[match[i]] = true;
    auto level_before = [&](size_t i) { /* the level of the kept character before i, or the base */
        for (size_t k = i; k-- > 0;) if (!removed(in[k])) return levels[k];
        return base;
    };
    auto level_after = [&](size_t i) {
        for (size_t k = i + 1; k < n; k++) if (!removed(in[k])) return levels[k];
        return base;
    };
    for (size_t r = 0; r < runs.size(); r++) {
        if (is_matched_pdi[runs[r].front()]) continue; /* continues an earlier sequence */
        std::vector<size_t> seq = runs[r];
        while (isolate_initiator(in[seq.back()]) && match[seq.back()] != SIZE_MAX) {
            size_t pdi = match[seq.back()];
            size_t next = pdi < n ? run_of[pdi] : SIZE_MAX;
            if (next == SIZE_MAX) break;
            seq.insert(seq.end(), runs[next].begin(), runs[next].end());
        }
        uint8_t lvl = levels[seq.front()];
        uint8_t prev = level_before(seq.front());
        uint8_t nxt = isolate_initiator(in[seq.back()]) ? base : level_after(seq.back());
        C sos = std::max(lvl, prev) % 2 ? C::R : C::L;
        C eos = std::max(lvl, nxt) % 2 ? C::R : C::L;
        std::vector<C> types;
        std::vector<uint32_t> cps;
        for (size_t i : seq) {
            types.push_back(t[i]);
            if (code_points && code_points->size() == n) cps.push_back((*code_points)[i]);
        }
        std::vector<uint8_t> out;
        resolve_sequence(types, out, lvl, sos, eos, cps);
        for (size_t k = 0; k < seq.size(); k++) levels[seq[k]] = out[k];
    }
    /* removed characters take the level of the character before them */
    for (size_t i = 0; i < n; i++)
        if (removed(in[i])) levels[i] = i ? levels[i - 1] : base;
    return levels;
}

std::vector<size_t> bidi_visual_order(const std::vector<uint8_t> &levels)
{
    std::vector<size_t> order(levels.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    if (levels.empty()) return order;
    uint8_t hi = 0, lo = 255;
    for (uint8_t l : levels) { hi = std::max(hi, l); if (l % 2) lo = std::min(lo, l); }
    for (int l = hi; l >= int(lo) && l > 0; l--) {
        for (size_t i = 0; i < order.size();) {
            if (levels[order[i]] < l) { i++; continue; }
            size_t j = i;
            while (j < order.size() && levels[order[j]] >= l) j++;
            std::reverse(order.begin() + long(i), order.begin() + long(j));
            i = j;
        }
    }
    return order;
}

} // namespace veyra::css

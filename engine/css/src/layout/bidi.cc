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

std::vector<uint8_t> bidi_levels(const std::vector<BidiClass> &in, uint8_t base)
{
    using C = BidiClass;
    const size_t n = in.size();
    std::vector<C> t = in;
    const C sos = base ? C::R : C::L;

    /* W1: a mark takes the class of what precedes it (sos at the start) */
    for (size_t i = 0; i < n; i++)
        if (t[i] == C::NSM) t[i] = i ? (t[i - 1] == C::ON || t[i - 1] == C::WS ? C::ON : t[i - 1]) : sos;
    /* W2: EN after AL becomes AN; W3: AL becomes R */
    {
        C strong = sos;
        for (size_t i = 0; i < n; i++) {
            if (t[i] == C::L || t[i] == C::R || t[i] == C::AL) strong = t[i];
            else if (t[i] == C::EN && strong == C::AL) t[i] = C::AN;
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
        C strong = sos;
        for (size_t i = 0; i < n; i++) {
            if (t[i] == C::L || t[i] == C::R) strong = t[i];
            else if (t[i] == C::EN && strong == C::L) t[i] = C::L;
        }
    }
    /* N1/N2: a run of neutrals takes the direction both neighbours agree on (numbers count as R), else the base */
    auto dir = [&](C c) { return (c == C::L) ? C::L : C::R; };
    for (size_t i = 0; i < n; i++) {
        if (t[i] != C::ON && t[i] != C::WS && t[i] != C::B) continue;
        size_t j = i;
        while (j < n && (t[j] == C::ON || t[j] == C::WS || t[j] == C::B)) j++;
        C before = i ? dir(t[i - 1]) : sos;
        C after = j < n ? dir(t[j]) : sos;
        C fill = before == after ? before : (base ? C::R : C::L);
        for (size_t k = i; k < j; k++) t[k] = fill;
        i = j - 1;
    }
    /* I1/I2 */
    std::vector<uint8_t> lv(n);
    for (size_t i = 0; i < n; i++) {
        uint8_t l = base;
        if (l % 2 == 0) { if (t[i] == C::R) l += 1; else if (t[i] == C::AN || t[i] == C::EN) l += 2; }
        else if (t[i] == C::L || t[i] == C::EN || t[i] == C::AN) l += 1;
        lv[i] = l;
    }
    return lv;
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

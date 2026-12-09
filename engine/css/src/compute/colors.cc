/* Colors' computed values: see colors.h */
#include "colors.h"

#include "../values/color.h"
#include "../values/consume.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace aperture::css {

namespace {

constexpr double kPi = 3.14159265358979323846;

/* --- color spaces ----------------------------------------------------------- */

/* A color in one space, its channels in the units relative colors use:
   sRGB-family 0..1 (rgb() 0..255 only at the edges), hsl/hwb's second and
   third channels 0..100, Lab's L 0..100, OKLab's 0..1, hues in degrees */
struct Col {
    ValueId space = ValueId::Srgb; /* Srgb for rgb(), Hsl, Hwb, Lab, Lch, Oklab, Oklch, or color()'s */
    std::array<double, 3> c {};
    std::array<bool, 3> none {};
    double alpha = 1;
    bool alpha_none = false;
    bool legacy = false; /* an sRGB color in a legacy form: computes to rgb() */
};

using Vec = std::array<double, 3>;
using Mat = std::array<double, 9>;

Vec mul(const Mat &m, const Vec &v)
{
    return { m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2],
             m[6] * v[0] + m[7] * v[1] + m[8] * v[2] };
}

/* css-color-4 18's matrices */
const Mat kSrgbToXyz = { 506752.0 / 1228815, 87881.0 / 245763, 12673.0 / 70218,
                         87098.0 / 409605,   175762.0 / 245763, 12673.0 / 175545,
                         7918.0 / 409605,    87881.0 / 737289,  1001167.0 / 1053270 };
const Mat kXyzToSrgb = { 12831.0 / 3959,     -329.0 / 214,       -1974.0 / 3959,
                         -851781.0 / 878810, 1648619.0 / 878810, 36519.0 / 878810,
                         705.0 / 12673,      -2585.0 / 12673,    705.0 / 667 };
const Mat kP3ToXyz = { 608311.0 / 1250200, 189793.0 / 714400, 198249.0 / 1000160,
                       35783.0 / 156275,   247089.0 / 357200, 198249.0 / 2500400,
                       0,                  32229.0 / 714400,  5220557.0 / 5000800 };
const Mat kXyzToP3 = { 446124.0 / 178915, -333277.0 / 357830, -72051.0 / 178915,
                       -14852.0 / 17905,  63121.0 / 35810,    423.0 / 17905,
                       11844.0 / 330415,  -50337.0 / 660830,  316169.0 / 330415 };
const Mat kA98ToXyz = { 573536.0 / 994567,  263643.0 / 1420810, 187206.0 / 994567,
                        591459.0 / 1989134, 6239551.0 / 9945670, 374412.0 / 4972835,
                        53769.0 / 1989134,  351524.0 / 4972835, 4929758.0 / 4972835 };
const Mat kXyzToA98 = { 1829569.0 / 896150,  -506331.0 / 896150,  -308931.0 / 896150,
                        -851781.0 / 878810,  1648619.0 / 878810,  36519.0 / 878810,
                        16779.0 / 1248040,   -147721.0 / 1248040, 1266979.0 / 1248040 };
const Mat kRec2020ToXyz = { 63426534.0 / 99577255, 20160776.0 / 139408157,  47086771.0 / 278816314,
                            26158966.0 / 99577255, 472592308.0 / 697040785, 8267143.0 / 139408157,
                            0,                     19567812.0 / 697040785,  295819943.0 / 278816314 };
const Mat kXyzToRec2020 = { 30757411.0 / 17917100, -6372589.0 / 17917100, -4539589.0 / 17917100,
                            -19765991.0 / 29648200, 47925759.0 / 29648200, 467509.0 / 29648200,
                            792561.0 / 44930125,    -1921689.0 / 44930125, 42328811.0 / 44930125 };
/* ProPhoto is D50 */
const Mat kProphotoToXyz50 = { 0.79776664490064230, 0.13518129740053308, 0.03134773412839220,
                               0.28807482881940130, 0.71183523424187300, 0.00008993693872564,
                               0,                   0,                   0.82510460251046020 };
const Mat kXyz50ToProphoto = { 1.34578688164715830,  -0.25557208737979464, -0.05110186497554526,
                               -0.54463070512490190, 1.50824774284514680,  0.02052744743642139,
                               0,                    0,                    1.21196754563894520 };
const Mat kD65ToD50 = { 1.0479297925449969,    0.022946870601609652, -0.05019226628920524,
                        0.02962780877005599,   0.9904344267538799,   -0.017073799063418826,
                        -0.009243040646204504, 0.015055191490298152, 0.7518742814281371 };
const Mat kD50ToD65 = { 0.955473421488075,    -0.02309845494876471,  0.06325924320057072,
                        -0.0283697093338637,  1.0099953980813041,    0.021041441191917323,
                        0.012314014864481998, -0.020507649298898964, 1.330365926242124 };
const Mat kXyzToLms = { 0.8190224379967030, 0.3619062600528904, -0.1288737815209879,
                        0.0329836539323885, 0.9292868615863434, 0.0361446663506424,
                        0.0481771893596242, 0.2642395317527308, 0.6335478284694309 };
const Mat kLmsToOklab = { 0.2104542683093140, 0.7936177747023054,  -0.0040720430116193,
                          1.9779985324311684, -2.4285922420485799, 0.4505937096174110,
                          0.0259040424655478, 0.7827717124575296,  -0.8086757549230774 };
const Mat kLmsToXyz = { 1.2268798758459243,  -0.5578149944602171, 0.2813910456659647,
                        -0.0405757452148008, 1.1122868032803170,  -0.0717110580655164,
                        -0.0763729366746601, -0.4214933324022432, 1.5869240198367816 };
const Mat kOklabToLms = { 1, 0.3963377773761749,  0.2158037573099136,
                          1, -0.1055613458156586, -0.0638541728258133,
                          1, -0.0894841775298119, -1.2914855480194092 };
const Vec kD50White = { 0.3457 / 0.3585, 1, (1 - 0.3457 - 0.3585) / 0.3585 };

double srgb_to_linear(double c)
{
    double a = std::fabs(c);
    double v = a <= 0.04045 ? a / 12.92 : std::pow((a + 0.055) / 1.055, 2.4);
    return std::copysign(v, c);
}
double srgb_from_linear(double c)
{
    double a = std::fabs(c);
    double v = a > 0.0031308 ? 1.055 * std::pow(a, 1 / 2.4) - 0.055 : 12.92 * a;
    return std::copysign(v, c);
}
double a98_to_linear(double c) { return std::copysign(std::pow(std::fabs(c), 563.0 / 256), c); }
double a98_from_linear(double c) { return std::copysign(std::pow(std::fabs(c), 256.0 / 563), c); }
double prophoto_to_linear(double c)
{
    double a = std::fabs(c);
    return a <= 16.0 / 512 ? c / 16 : std::copysign(std::pow(a, 1.8), c);
}
double prophoto_from_linear(double c)
{
    double a = std::fabs(c);
    return a >= 1.0 / 512 ? std::copysign(std::pow(a, 1 / 1.8), c) : 16 * c;
}
constexpr double kRecAlpha = 1.09929682680944, kRecBeta = 0.018053968510807;
double rec2020_to_linear(double c)
{
    double a = std::fabs(c);
    return a < kRecBeta * 4.5 ? c / 4.5 : std::copysign(std::pow((a + kRecAlpha - 1) / kRecAlpha, 1 / 0.45), c);
}
double rec2020_from_linear(double c)
{
    double a = std::fabs(c);
    return a > kRecBeta ? std::copysign(kRecAlpha * std::pow(a, 0.45) - (kRecAlpha - 1), c) : 4.5 * c;
}

Vec apply(double (*f)(double), Vec v) { return { f(v[0]), f(v[1]), f(v[2]) }; }

Vec hsl_to_srgb(Vec hsl)
{
    double h = std::fmod(hsl[0], 360), s = hsl[1] / 100, l = hsl[2] / 100;
    if (h < 0)
        h += 360;
    auto f = [&](double n) {
        double k = std::fmod(n + h / 30, 12);
        double a = s * std::min(l, 1 - l);
        return l - a * std::max(-1.0, std::min({ k - 3, 9 - k, 1.0 }));
    };
    return { f(0), f(8), f(4) };
}

Vec srgb_to_hsl(Vec rgb)
{
    double mx = std::max({ rgb[0], rgb[1], rgb[2] }), mn = std::min({ rgb[0], rgb[1], rgb[2] });
    double h = std::nan(""), s = 0, l = (mn + mx) / 2, d = mx - mn;
    if (d != 0) {
        s = (l == 0 || l == 1) ? 0 : (mx - l) / std::min(l, 1 - l);
        if (mx == rgb[0])
            h = (rgb[1] - rgb[2]) / d + (rgb[1] < rgb[2] ? 6 : 0);
        else if (mx == rgb[1])
            h = (rgb[2] - rgb[0]) / d + 2;
        else
            h = (rgb[0] - rgb[1]) / d + 4;
        h *= 60;
    }
    if (s < 0) { /* very out of gamut colors */
        h += 180;
        s = std::fabs(s);
    }
    if (h >= 360)
        h -= 360;
    return { h, s * 100, l * 100 };
}

Vec hwb_to_srgb(Vec hwb)
{
    double w = hwb[1] / 100, b = hwb[2] / 100;
    if (w + b >= 1) {
        double gray = w / (w + b);
        return { gray, gray, gray };
    }
    Vec rgb = hsl_to_srgb({ hwb[0], 100, 50 });
    for (double &x : rgb)
        x = x * (1 - w - b) + w;
    return rgb;
}

Vec srgb_to_hwb(Vec rgb)
{
    Vec hsl = srgb_to_hsl(rgb);
    double w = std::min({ rgb[0], rgb[1], rgb[2] }), b = 1 - std::max({ rgb[0], rgb[1], rgb[2] });
    if (w + b >= 1 - 1e-12)
        hsl[0] = std::nan("");
    return { hsl[0], w * 100, b * 100 };
}

Vec xyz50_to_lab(Vec xyz)
{
    constexpr double e = 216.0 / 24389, k = 24389.0 / 27;
    Vec f;
    for (int i = 0; i < 3; i++) {
        double t = xyz[i] / kD50White[i];
        f[i] = t > e ? std::cbrt(t) : (k * t + 16) / 116;
    }
    return { 116 * f[1] - 16, 500 * (f[0] - f[1]), 200 * (f[1] - f[2]) };
}

Vec lab_to_xyz50(Vec lab)
{
    constexpr double e = 216.0 / 24389, k = 24389.0 / 27;
    double fy = (lab[0] + 16) / 116, fx = lab[1] / 500 + fy, fz = fy - lab[2] / 200;
    double x = std::pow(fx, 3) > e ? std::pow(fx, 3) : (116 * fx - 16) / k;
    double y = lab[0] > k * e ? std::pow(fy, 3) : lab[0] / k;
    double z = std::pow(fz, 3) > e ? std::pow(fz, 3) : (116 * fz - 16) / k;
    return { x * kD50White[0], y * kD50White[1], z * kD50White[2] };
}

Vec to_polar(Vec v, double epsilon)
{
    double c = std::sqrt(v[1] * v[1] + v[2] * v[2]);
    double h = std::atan2(v[2], v[1]) * 180 / kPi;
    if (h < 0)
        h += 360;
    if (c <= epsilon)
        h = std::nan(""); /* achromatic: the hue is missing */
    return { v[0], c, h };
}

Vec from_polar(Vec v)
{
    double h = std::isnan(v[2]) ? 0 : v[2] * kPi / 180;
    return { v[0], v[1] * std::cos(h), v[1] * std::sin(h) };
}

/* any space to XYZ (D65) */
Vec to_xyz(ValueId space, Vec c)
{
    switch (space) {
    case ValueId::Srgb: return mul(kSrgbToXyz, apply(srgb_to_linear, c));
    case ValueId::SrgbLinear: return mul(kSrgbToXyz, c);
    case ValueId::Hsl: return mul(kSrgbToXyz, apply(srgb_to_linear, hsl_to_srgb(c)));
    case ValueId::Hwb: return mul(kSrgbToXyz, apply(srgb_to_linear, hwb_to_srgb(c)));
    case ValueId::DisplayP3: return mul(kP3ToXyz, apply(srgb_to_linear, c));
    case ValueId::DisplayP3Linear: return mul(kP3ToXyz, c);
    case ValueId::A98Rgb: return mul(kA98ToXyz, apply(a98_to_linear, c));
    case ValueId::ProphotoRgb: return mul(kD50ToD65, mul(kProphotoToXyz50, apply(prophoto_to_linear, c)));
    case ValueId::Rec2020: return mul(kRec2020ToXyz, apply(rec2020_to_linear, c));
    case ValueId::Rec2100Linear: return mul(kRec2020ToXyz, c);
    case ValueId::XyzD50: return mul(kD50ToD65, c);
    case ValueId::XyzD65: return c;
    case ValueId::Lab: return mul(kD50ToD65, lab_to_xyz50(c));
    case ValueId::Lch: return mul(kD50ToD65, lab_to_xyz50(from_polar(c)));
    case ValueId::Oklab:
    case ValueId::Oklch: {
        Vec lab = space == ValueId::Oklch ? from_polar(c) : c;
        Vec lms = mul(kOklabToLms, lab);
        for (double &x : lms)
            x = x * x * x;
        return mul(kLmsToXyz, lms);
    }
    default: return c;
    }
}

Vec from_xyz(ValueId space, Vec xyz)
{
    switch (space) {
    case ValueId::Srgb: return apply(srgb_from_linear, mul(kXyzToSrgb, xyz));
    case ValueId::SrgbLinear: return mul(kXyzToSrgb, xyz);
    case ValueId::Hsl: return srgb_to_hsl(apply(srgb_from_linear, mul(kXyzToSrgb, xyz)));
    case ValueId::Hwb: return srgb_to_hwb(apply(srgb_from_linear, mul(kXyzToSrgb, xyz)));
    case ValueId::DisplayP3: return apply(srgb_from_linear, mul(kXyzToP3, xyz));
    case ValueId::DisplayP3Linear: return mul(kXyzToP3, xyz);
    case ValueId::A98Rgb: return apply(a98_from_linear, mul(kXyzToA98, xyz));
    case ValueId::ProphotoRgb: return apply(prophoto_from_linear, mul(kXyz50ToProphoto, mul(kD65ToD50, xyz)));
    case ValueId::Rec2020: return apply(rec2020_from_linear, mul(kXyzToRec2020, xyz));
    case ValueId::Rec2100Linear: return mul(kXyzToRec2020, xyz);
    case ValueId::XyzD50: return mul(kD65ToD50, xyz);
    case ValueId::XyzD65: return xyz;
    case ValueId::Lab: return xyz50_to_lab(mul(kD65ToD50, xyz));
    case ValueId::Lch: return to_polar(xyz50_to_lab(mul(kD65ToD50, xyz)), 0.0015);
    case ValueId::Oklab:
    case ValueId::Oklch: {
        Vec lms = mul(kXyzToLms, xyz);
        for (double &x : lms)
            x = std::cbrt(x);
        Vec lab = mul(kLmsToOklab, lms);
        return space == ValueId::Oklch ? to_polar(lab, 0.000004) : lab;
    }
    default: return xyz;
    }
}

bool hue_channel(ValueId space, int i)
{
    return ((space == ValueId::Hsl || space == ValueId::Hwb) && i == 0) ||
           ((space == ValueId::Lch || space == ValueId::Oklch) && i == 2);
}

/* css-color-4 12.2 "analogous components": which kind each channel is */
enum class Kind { Red, Green, Blue, Lightness, Colorfulness, Hue, OpponentA, OpponentB, Other };
Kind kind_of(ValueId space, int i)
{
    switch (space) {
    case ValueId::Hsl: return i == 0 ? Kind::Hue : i == 1 ? Kind::Colorfulness : Kind::Lightness;
    case ValueId::Hwb: return i == 0 ? Kind::Hue : Kind::Other;
    case ValueId::Lab:
    case ValueId::Oklab: return i == 0 ? Kind::Lightness : i == 1 ? Kind::OpponentA : Kind::OpponentB;
    case ValueId::Lch:
    case ValueId::Oklch: return i == 0 ? Kind::Lightness : i == 1 ? Kind::Colorfulness : Kind::Hue;
    case ValueId::XyzD50:
    case ValueId::XyzD65: return Kind::Other;
    default: return i == 0 ? Kind::Red : i == 1 ? Kind::Green : Kind::Blue;
    }
}

/* c in another space; missing channels carried over to analogous ones,
   and achromatic hues (NaN) missing */
Col convert(const Col &c, ValueId space)
{
    Col out;
    out.space = space;
    out.alpha = c.alpha;
    out.alpha_none = c.alpha_none;
    if (c.space == space) {
        out.c = c.c;
        out.none = c.none;
        return out;
    }
    Vec in = c.c;
    for (int i = 0; i < 3; i++)
        if (c.none[i] || std::isnan(in[i]))
            in[i] = 0;
    Vec v = from_xyz(space, to_xyz(c.space, in));
    for (int i = 0; i < 3; i++) {
        out.c[i] = v[i];
        if (std::isnan(v[i])) {
            out.c[i] = 0;
            out.none[i] = true;
        }
    }
    for (int i = 0; i < 3; i++) {
        if (!c.none[i])
            continue;
        Kind k = kind_of(c.space, i);
        if (k == Kind::Other)
            continue;
        for (int j = 0; j < 3; j++)
            if (kind_of(space, j) == k)
                out.none[j] = true;
    }
    return out;
}

/* --- reading the parser's values ------------------------------------------------ */

/* the number 100% stands for in a channel (as the parser has it) */
double percent_base(ValueId space, int i)
{
    switch (space) {
    case ValueId::Rgb: return 255;
    case ValueId::Hsl:
    case ValueId::Hwb: return i == 0 ? 0 : 100;
    case ValueId::Lab: return i == 0 ? 100 : 125;
    case ValueId::Oklab: return i == 0 ? 1 : 0.4;
    case ValueId::Lch: return i == 0 ? 100 : i == 1 ? 150 : 0;
    case ValueId::Oklch: return i == 0 ? 1 : i == 1 ? 0.4 : 0;
    default: return 1;
    }
}

double degrees(const Value &v)
{
    switch (v.unit) {
    case Unit::Rad: return v.number * 180 / kPi;
    case Unit::Grad: return v.number * 0.9;
    case Unit::Turn: return v.number * 360;
    default: return v.number;
    }
}

/* a channel's number: a number, a percentage of base, an angle in degrees,
   or math that comes down to one; nullopt otherwise */
std::optional<double> channel_number(Value v, double base)
{
    if (v.kind == ValueKind::Math || v.kind == ValueKind::MathOp) {
        v = math::simplify(std::move(v));
        if (v.kind == ValueKind::Math && v.id == ValueId::Calc && v.items.size() == 1)
            v = v.items[0];
    }
    if (v.kind != ValueKind::Numeric)
        return std::nullopt;
    double n = v.number;
    if (v.unit == Unit::Percentage)
        n = n / 100 * base;
    else if (unit_category(v.unit) == Category::Angle)
        n = degrees(v);
    else if (v.unit != Unit::Number && v.unit != Unit::Integer)
        return std::nullopt;
    return n;
}

/* the color space a parsed Color's id names, as Col has it */
ValueId col_space(ValueId id) { return id == ValueId::Rgb ? ValueId::Srgb : id; }

/* the parser's resolved channels to Col's units */
double from_parser(ValueId space, int i, double v)
{
    if (space == ValueId::Rgb)
        return v / 255;
    if ((space == ValueId::Hsl || space == ValueId::Hwb) && i > 0)
        return v * 100; /* the parser keeps them as fractions */
    return v;
}

std::optional<Col> resolve(const Value &v, const ColorEnv &env);

/* the per-space clamps (Blink's MakePerColorSpaceAdjustments, css-color-4's) */
void adjust(Col &c)
{
    for (int i = 0; i < 3; i++) {
        if (c.none[i])
            continue;
        double &x = c.c[i];
        if (std::isnan(x))
            x = 0;
        if (hue_channel(c.space, i)) {
            if (!std::isfinite(x))
                x = 0;
            x = std::fmod(std::fmod(x, 360.0) + 360.0, 360.0);
        }
    }
    if (c.space == ValueId::Hsl || c.space == ValueId::Hwb)
        for (int i : { 1, 2 })
            if (!c.none[i])
                c.c[i] = std::max(0.0, c.c[i]);
    if (c.space == ValueId::Lab || c.space == ValueId::Lch || c.space == ValueId::Oklab || c.space == ValueId::Oklch) {
        double max_l = c.space == ValueId::Lab || c.space == ValueId::Lch ? 100 : 1;
        if (!c.none[0])
            c.c[0] = std::clamp(c.c[0], 0.0, max_l);
        if ((c.space == ValueId::Lch || c.space == ValueId::Oklch) && !c.none[1])
            c.c[1] = std::max(c.c[1], 0.0);
    }
    if (!c.alpha_none)
        c.alpha = std::isnan(c.alpha) ? 0 : std::clamp(c.alpha, 0.0, 1.0);
}

/* rgb() hsl() lab()... color(): resolved by the parser, or with math it
   couldn't do then (keep_pair) */
std::optional<Col> absolute_color(const Value &v)
{
    if (v.items.size() != 4) { /* a hex color */
        Col c;
        c.space = ValueId::Srgb;
        c.legacy = true;
        c.c = { ((v.rgba >> 24) & 0xff) / 255.0, ((v.rgba >> 16) & 0xff) / 255.0, ((v.rgba >> 8) & 0xff) / 255.0 };
        c.alpha = (v.rgba & 0xff) / 255.0;
        return c;
    }
    Col c;
    c.space = col_space(v.id);
    c.legacy = v.id == ValueId::Rgb || v.id == ValueId::Hsl || v.id == ValueId::Hwb;
    for (int i = 0; i < 3; i++) {
        const Value &x = v.items[i];
        if (x.is(ValueId::None)) {
            c.none[i] = true;
            continue;
        }
        if (!v.keep_pair) {
            c.c[i] = from_parser(v.id, i, x.kind == ValueKind::Numeric ? x.number : 0);
            continue;
        }
        std::optional<double> n = channel_number(x, percent_base(v.id, i));
        if (!n)
            return std::nullopt;
        /* as the parser would have: rgb() channels out of 0..255 clamp (and
           its other numbers are 0..255 too) */
        if (v.id == ValueId::Rgb)
            *n = std::isnan(*n) ? 0 : std::clamp(*n, 0.0, 255.0);
        c.c[i] = v.id == ValueId::Rgb ? *n / 255 : *n;
    }
    const Value &a = v.items[3];
    if (a.is(ValueId::None)) {
        c.alpha_none = true;
    } else if (!v.keep_pair) {
        c.alpha = a.kind == ValueKind::Numeric ? a.number : 1;
    } else {
        std::optional<double> n = channel_number(a, 1);
        if (!n)
            return std::nullopt;
        c.alpha = *n;
    }
    adjust(c);
    return c;
}

/* math with a relative color's channel keywords in it, each replaced by its number */
Value substitute_channels(Value v, const std::array<std::pair<ValueId, double>, 4> &channels)
{
    if (v.kind == ValueKind::Keyword || v.kind == ValueKind::CustomIdent) /* in math: custom idents */
        for (auto &[id, n] : channels)
            if (id != ValueId::Invalid && (v.kind == ValueKind::Keyword ? v.id == id : v.text == value_name(id)))
                return Value::numeric(n, Unit::Number);
    for (Value &item : v.items)
        item = substitute_channels(std::move(item), channels);
    return v;
}

ValueId channel_keyword(ValueId space, int i)
{
    switch (space) {
    case ValueId::Hsl: return std::array { ValueId::H, ValueId::S, ValueId::L }[i];
    case ValueId::Hwb: return std::array { ValueId::H, ValueId::W, ValueId::B }[i];
    case ValueId::Lab:
    case ValueId::Oklab: return std::array { ValueId::L, ValueId::A, ValueId::B }[i];
    case ValueId::Lch:
    case ValueId::Oklch: return std::array { ValueId::L, ValueId::C, ValueId::H }[i];
    case ValueId::XyzD50:
    case ValueId::XyzD65: return std::array { ValueId::X, ValueId::Y, ValueId::Z }[i];
    default: return std::array { ValueId::R, ValueId::G, ValueId::B }[i];
    }
}

/* rgb(from <color> r g b / alpha) and the like (css-color-5 4) */
std::optional<Col> relative_color(const Value &v, const ColorEnv &env)
{
    std::optional<Col> origin = resolve(v.items[0], env);
    if (!origin)
        return std::nullopt;
    if (v.id == ValueId::Alpha) { /* alpha(from <color> / <alpha>) */
        Col out = *origin;
        out.legacy = false;
        std::array<std::pair<ValueId, double>, 4> channels {};
        channels[3] = { ValueId::Alpha, origin->alpha_none ? 0 : origin->alpha };
        const Value &a = v.items[1];
        if (a.is(ValueId::None)) {
            out.alpha_none = true;
        } else if (a.is(ValueId::Alpha)) {
            /* the origin's alpha, missing or not */
        } else {
            std::optional<double> n = channel_number(substitute_channels(a, channels), 1);
            if (!n)
                return std::nullopt;
            out.alpha = *n;
            out.alpha_none = false;
        }
        adjust(out);
        return out;
    }
    ValueId parser_space = v.id;
    ValueId space = col_space(parser_space);
    Col from = convert(*origin, space);
    /* channel keywords in the units the function takes: rgb()'s 0..255 */
    std::array<std::pair<ValueId, double>, 4> channels {};
    for (int i = 0; i < 3; i++) {
        double n = from.none[i] ? 0 : from.c[i];
        if (parser_space == ValueId::Rgb)
            n *= 255;
        channels[i] = { channel_keyword(parser_space, i), n };
    }
    channels[3] = { ValueId::Alpha, from.alpha_none ? 0 : from.alpha };
    Col out;
    out.space = space;
    for (int i = 0; i < 3; i++) {
        const Value &x = v.items[i + 1];
        if (x.is(ValueId::None)) {
            out.none[i] = true;
            continue;
        }
        if (x.kind == ValueKind::Keyword && x.id == channels[i].first && from.none[i]) {
            out.none[i] = true; /* a missing channel passed through stays missing */
            continue;
        }
        double base = percent_base(parser_space, i);
        std::optional<double> n = channel_number(substitute_channels(x, channels), base);
        if (!n)
            return std::nullopt;
        out.c[i] = parser_space == ValueId::Rgb ? *n / 255 : *n;
    }
    const Value &a = v.items[4];
    bool given = !(a.kind == ValueKind::Keyword && a.id == ValueId::Invalid);
    if (!given || (a.is(ValueId::Alpha) && from.alpha_none)) {
        out.alpha = from.alpha;
        out.alpha_none = from.alpha_none;
    } else if (a.is(ValueId::None)) {
        out.alpha_none = true;
    } else {
        std::optional<double> n = channel_number(substitute_channels(a, channels), 1);
        if (!n)
            return std::nullopt;
        out.alpha = *n;
    }
    adjust(out);
    return out;
}

/* two colors already in space, mixed t of the way from x to y: premultiplied,
   hues the hue method's way, a missing channel or alpha taking the other's */
Col mix_two(const Col &x, const Col &y, double t, ValueId space, ValueId hue)
{
    Col out;
    out.space = space;
    double ax = x.alpha_none ? y.alpha : x.alpha, ay = y.alpha_none ? x.alpha : y.alpha;
    out.alpha_none = x.alpha_none && y.alpha_none;
    double alpha = ax + (ay - ax) * t;
    for (int i = 0; i < 3; i++) {
        bool nx = x.none[i], ny = y.none[i];
        if (nx && ny) {
            out.none[i] = true;
            continue;
        }
        double cx = nx ? y.c[i] : x.c[i], cy = ny ? x.c[i] : y.c[i];
        if (hue_channel(space, i)) {
            double d = cy - cx;
            if (hue == ValueId::Shorter) {
                if (d > 180)
                    cx += 360;
                else if (d < -180)
                    cy += 360;
            } else if (hue == ValueId::Longer) {
                if (d > 0 && d < 180)
                    cx += 360;
                else if (d > -180 && d <= 0)
                    cy += 360;
            } else if (hue == ValueId::Increasing) {
                if (d < 0)
                    cy += 360;
            } else if (hue == ValueId::Decreasing) {
                if (d > 0)
                    cx += 360;
            }
            out.c[i] = std::fmod(cx + (cy - cx) * t, 360.0);
            continue;
        }
        double px = cx * ax, py = cy * ay;
        double m = px + (py - px) * t;
        out.c[i] = alpha == 0 ? m : m / alpha;
    }
    out.alpha = alpha;
    return out;
}

/* color-mix() (css-color-5 3), with one color or more: the percentages
   normalized (those left out share what's left of 100%; a total under 100%
   is an alpha multiplier), then the colors mixed pairwise from the left,
   each step weighted by the shares so far (all-zero shares: halves), as
   WPT's color-computed-color-mix-function.html has it */
std::optional<Col> mix(const Value &v, const ColorEnv &env)
{
    const Value &space_v = v.items[0], &hue_v = v.items[1];
    ValueId space = space_v.kind == ValueKind::Keyword && space_v.id != ValueId::Invalid ? space_v.id : ValueId::Oklab;
    ValueId hue = hue_v.kind == ValueKind::Keyword && hue_v.id != ValueId::Invalid ? hue_v.id : ValueId::Shorter;
    size_t n = (v.items.size() - 2) / 2;
    if (n == 0)
        return std::nullopt;
    std::vector<Col> colors;
    std::vector<std::optional<double>> given;
    double sum_given = 0;
    size_t missing = 0;
    for (size_t i = 0; i < n; i++) {
        std::optional<Col> c = resolve(v.items[2 + 2 * i], env);
        if (!c)
            return std::nullopt;
        colors.push_back(convert(*c, space));
        const Value &p = v.items[3 + 2 * i];
        if (p.kind == ValueKind::Keyword && p.id == ValueId::Invalid) {
            given.push_back(std::nullopt);
            missing++;
            continue;
        }
        std::optional<double> x = channel_number(p, 100);
        if (!x)
            return std::nullopt;
        double f = std::clamp(*x / 100, 0.0, 1.0);
        given.push_back(f);
        sum_given += f;
    }
    std::vector<double> share;
    for (const std::optional<double> &g : given)
        share.push_back(g ? *g : missing == n ? 1.0 / double(n) : std::max(0.0, 1 - sum_given) / double(missing));
    double sum = 0;
    for (double x : share)
        sum += x;
    double alpha_mult = std::min(sum, 1.0);
    Col acc = colors[0];
    double w = share[0];
    for (size_t i = 1; i < n; i++) {
        double total = w + share[i];
        double t = total <= 0 ? 0.5 : share[i] / total;
        acc = mix_two(acc, colors[i], t, space, hue);
        w = total;
    }
    acc.space = space;
    acc.legacy = false;
    acc.alpha *= alpha_mult;
    adjust(acc);
    return acc;
}

double relative_luminance(const Col &c)
{
    Col s = convert(c, ValueId::Srgb);
    Vec lin = apply(srgb_to_linear, { std::clamp(s.c[0], 0.0, 1.0), std::clamp(s.c[1], 0.0, 1.0),
                                      std::clamp(s.c[2], 0.0, 1.0) });
    return 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2];
}

Col legacy_rgb(uint32_t rgb, double alpha = 1)
{
    Col c;
    c.space = ValueId::Srgb;
    c.legacy = true;
    c.c = { ((rgb >> 16) & 0xff) / 255.0, ((rgb >> 8) & 0xff) / 255.0, (rgb & 0xff) / 255.0 };
    c.alpha = alpha;
    return c;
}

struct Named {
    ValueId id;
    uint32_t rgb;
};
const Named kNamed[] = {
#include "named_colors.gen.inc"
};

/* css-color-4 6.3: the deprecated system colors are the same as these */
ValueId undeprecated(ValueId id)
{
    switch (id) {
    case ValueId::Activeborder:
    case ValueId::Inactiveborder:
    case ValueId::Threeddarkshadow:
    case ValueId::Threedhighlight:
    case ValueId::Threedlightshadow:
    case ValueId::Threedshadow:
    case ValueId::Windowframe: return ValueId::Buttonborder;
    case ValueId::Activecaption:
    case ValueId::Appworkspace:
    case ValueId::Background:
    case ValueId::Inactivecaption:
    case ValueId::Infobackground:
    case ValueId::Scrollbar:
    case ValueId::Window: return ValueId::Canvas;
    case ValueId::Buttonhighlight:
    case ValueId::Buttonshadow:
    case ValueId::Threedface: return ValueId::Buttonface;
    case ValueId::Captiontext:
    case ValueId::Infotext:
    case ValueId::Menutext:
    case ValueId::Windowtext: return ValueId::Canvastext;
    case ValueId::Inactivecaptiontext: return ValueId::Graytext;
    default: return id;
    }
}

/* the system colors (css-color-4 6.2): their values are the UA's own; these
   are Chrome's light and dark ones */
std::optional<uint32_t> system_color(ValueId id, bool dark)
{
    switch (undeprecated(id)) {
    case ValueId::Canvas: return dark ? 0x121212 : 0xffffff;
    case ValueId::Field: return dark ? 0x3b3b3b : 0xffffff;
    case ValueId::Canvastext:
    case ValueId::Fieldtext:
    case ValueId::Buttontext:
    case ValueId::Selecteditemtext:
    case ValueId::Highlighttext: return dark ? 0xffffff : 0x000000;
    case ValueId::Marktext: return 0x000000;
    case ValueId::Linktext:
    case ValueId::WebkitLink: return dark ? 0x9e9eff : 0x0000ee;
    case ValueId::Visitedtext: return dark ? 0xd0adf0 : 0x551a8b;
    case ValueId::Activetext:
    case ValueId::WebkitActivelink: return dark ? 0xff9e9e : 0xff0000;
    case ValueId::Buttonface: return dark ? 0x6b6b6b : 0xefefef;
    case ValueId::Buttonborder: return dark ? 0x6b6b6b : 0x767676;
    case ValueId::Graytext: return dark ? 0x8e8e8e : 0x808080;
    case ValueId::Highlight:
    case ValueId::Selecteditem:
    case ValueId::Accentcolor: return dark ? 0x99c8ff : 0x0075ff;
    case ValueId::Accentcolortext: return dark ? 0x000000 : 0xffffff;
    case ValueId::Mark: return 0xffff00;
    case ValueId::WebkitFocusRingColor: return 0x101010;
    default: return std::nullopt;
    }
}

std::optional<Col> keyword_color(ValueId id, const ColorEnv &env)
{
    if (id == ValueId::Transparent)
        return legacy_rgb(0, 0);
    if (id == ValueId::Currentcolor) {
        if (!env.currentcolor)
            return std::nullopt;
        return resolve(*env.currentcolor, env);
    }
    for (const Named &n : kNamed)
        if (n.id == id)
            return legacy_rgb(n.rgb);
    if (id == ValueId::Grey)
        return legacy_rgb(0x808080);
    if (std::optional<uint32_t> s = system_color(id, env.dark))
        return legacy_rgb(*s);
    return legacy_rgb(0); /* the -internal- ones */
}

std::optional<Col> resolve(const Value &v, const ColorEnv &env)
{
    switch (v.kind) {
    case ValueKind::Keyword: return keyword_color(v.id, env);
    case ValueKind::Color: return absolute_color(v);
    case ValueKind::RelativeColor: return relative_color(v, env);
    case ValueKind::ColorMix:
        if (v.id == ValueId::PaletteMix)
            return std::nullopt;
        return mix(v, env);
    case ValueKind::Function:
        if (v.id == ValueId::LightDark && v.items.size() == 2)
            return resolve(v.items[env.dark ? 1 : 0], env);
        if (v.id == ValueId::ContrastColor && v.items.size() == 1) {
            std::optional<Col> c = resolve(v.items[0], env);
            if (!c)
                return std::nullopt;
            double l = relative_luminance(*c);
            double white = 1.05 / (l + 0.05), black = (l + 0.05) / 0.05;
            return legacy_rgb(white >= black ? 0xffffff : 0x000000);
        }
        return std::nullopt;
    default: return std::nullopt;
    }
}

/* Col to the Value the serializer writes: rgb() for legacy sRGB (the
   parser's 0..255 and hsl fractions), color(srgb ...) for other sRGB
   results, else the space itself */
Value to_value(const Col &c)
{
    Value v;
    v.kind = ValueKind::Color;
    Col x = c;
    if (c.space == ValueId::Hsl || c.space == ValueId::Hwb) {
        x = convert(c, ValueId::Srgb);
        x.legacy = c.legacy;
    }
    if (x.space == ValueId::Srgb && x.legacy) {
        v.id = ValueId::Rgb;
        /* snapped to 1e-6 so that floating point error doesn't decide the
           byte: hwb(0 60% 60%) is 0.5 * 255 = 127.5, rounding up, though
           0.6 / 1.2 comes out a hair under 0.5 */
        for (int i = 0; i < 3; i++)
            v.items.push_back(x.none[i] ? Value::keyword(ValueId::None)
                                        : Value::numeric(std::round(x.c[i] * 255 * 1e6) / 1e6, Unit::Number));
    } else {
        v.id = x.space;
        for (int i = 0; i < 3; i++) {
            double n = x.c[i];
            if (std::fabs(n) < 1e-12)
                n = 0;
            v.items.push_back(x.none[i] ? Value::keyword(ValueId::None) : Value::numeric(n, Unit::Number));
        }
    }
    v.items.push_back(x.alpha_none ? Value::keyword(ValueId::None) : Value::numeric(x.alpha, Unit::Number));
    return v;
}

bool color_keyword(ValueId id) { return is_color_keyword(id) || id == ValueId::Grey; }

} // namespace

bool is_color(const Value &v)
{
    switch (v.kind) {
    case ValueKind::Keyword: return color_keyword(v.id);
    case ValueKind::Color:
    case ValueKind::RelativeColor: return true;
    case ValueKind::ColorMix: return v.id != ValueId::PaletteMix;
    case ValueKind::Function: return v.id == ValueId::LightDark || v.id == ValueId::ContrastColor;
    default: return false;
    }
}

bool uses_currentcolor(const Value &v)
{
    if (v.is(ValueId::Currentcolor))
        return true;
    for (const Value &item : v.items)
        if (uses_currentcolor(item))
            return true;
    return false;
}

std::optional<Value> compute_color(const Value &v, const ColorEnv &env)
{
    /* a color as written keeps its form: hex and named colors, rgb() and
       its kind, are legacy sRGB */
    std::optional<Col> c = resolve(v, env);
    if (!c)
        return std::nullopt;
    return to_value(*c);
}

} // namespace aperture::css

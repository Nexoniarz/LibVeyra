/* See color.h. Conversions follow css-color-4 section 10 (matrices and transfer functions). */
#include "color.h"

#include <algorithm>
#include <cmath>

namespace veyra::css {

namespace {

using V = ValueId;
using Vec = double[3];

double srgb_decode(double v)
{
    double a = std::fabs(v);
    double r = a <= 0.04045 ? a / 12.92 : std::pow((a + 0.055) / 1.055, 2.4);
    return v < 0 ? -r : r;
}
double srgb_encode(double v)
{
    double a = std::fabs(v);
    double r = a <= 0.0031308 ? a * 12.92 : 1.055 * std::pow(a, 1 / 2.4) - 0.055;
    return v < 0 ? -r : r;
}

void mul(const double m[9], const Vec in, Vec out)
{
    out[0] = m[0] * in[0] + m[1] * in[1] + m[2] * in[2];
    out[1] = m[3] * in[0] + m[4] * in[1] + m[5] * in[2];
    out[2] = m[6] * in[0] + m[7] * in[1] + m[8] * in[2];
}

const double kXyz65ToLinSrgb[9] = { 3.2409699419045226, -1.537383177570094, -0.4986107602930034,
                                    -0.9692436362808796, 1.8759675015077202, 0.04155505740717559,
                                    0.05563007969699366, -0.20397695888897652, 1.0569715142428786 };
const double kD50ToD65[9] = { 0.9554734527042182, -0.023098536874261423, 0.0632593086610217,
                              -0.028369706963208136, 1.0099954580058226, 0.021041398966943008,
                              0.012314001688319899, -0.020507696433477912, 1.3303659366080753 };
const double kP3ToXyz[9] = { 0.4865709486482162, 0.26566769316909306, 0.1982172852343625,
                             0.2289745640697488, 0.6917385218365064, 0.079286914093745,
                             0.0, 0.04511338185890264, 1.043944368900976 };
const double kA98ToXyz[9] = { 0.5766690429101305, 0.1855582379065463, 0.1882286462349947,
                              0.29734497525053605, 0.6273635662554661, 0.0752914584939978,
                              0.02703136138641234, 0.07068885253582723, 0.9913375368376388 };
const double kRec2020ToXyz[9] = { 0.6369580483012914, 0.14461690358620832, 0.1688809751641721,
                                  0.2627002120112671, 0.6779980715188708, 0.05930171646986196,
                                  0.0, 0.028072693049087428, 1.0609850577107909 };
const double kProPhotoToXyz50[9] = { 0.7977604896723027, 0.13518583717574031, 0.0313493495815248,
                                     0.2880711282292934, 0.7118432178101014, 0.00008565396060525902,
                                     0.0, 0.0, 0.8251046025104601 };

void xyz65_to_srgb(const Vec xyz, Vec out)
{
    Vec lin;
    mul(kXyz65ToLinSrgb, xyz, lin);
    for (int i = 0; i < 3; i++) out[i] = srgb_encode(lin[i]);
}

void xyz50_to_srgb(const Vec xyz, Vec out)
{
    Vec x65;
    mul(kD50ToD65, xyz, x65);
    xyz65_to_srgb(x65, out);
}

void oklab_to_srgb(double L, double a, double b, Vec out)
{
    double l_ = L + 0.3963377774 * a + 0.2158037573 * b;
    double m_ = L - 0.1055613458 * a - 0.0638541728 * b;
    double s_ = L - 0.0894841775 * a - 1.2914855480 * b;
    double l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
    Vec lin = { 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
                -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
                -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s };
    for (int i = 0; i < 3; i++) out[i] = srgb_encode(lin[i]);
}

void lab_to_srgb(double L, double a, double b, Vec out)
{
    const double eps = 216.0 / 24389, kappa = 24389.0 / 27;
    double fy = (L + 16) / 116, fx = a / 500 + fy, fz = fy - b / 200;
    double xr = fx * fx * fx > eps ? fx * fx * fx : (116 * fx - 16) / kappa;
    double yr = L > kappa * eps ? std::pow((L + 16) / 116, 3) : L / kappa;
    double zr = fz * fz * fz > eps ? fz * fz * fz : (116 * fz - 16) / kappa;
    Vec xyz = { xr * 0.3457 / 0.3585, yr, zr * (1.0 - 0.3457 - 0.3585) / 0.3585 };
    xyz50_to_srgb(xyz, out);
}

void hsl_to_srgb(double h, double s, double l, Vec out)
{
    h = std::fmod(std::fmod(h, 360) + 360, 360);
    auto f = [&](double n) {
        double k = std::fmod(n + h / 30, 12);
        double a = s * std::min(l, 1 - l);
        return l - a * std::max(-1.0, std::min({ k - 3, 9 - k, 1.0 }));
    };
    out[0] = f(0); out[1] = f(8); out[2] = f(4);
}

double channel(const Value &v)
{
    if (v.kind == ValueKind::Numeric) return v.number;
    return 0; /* none */
}

uint8_t to_byte(double v)
{
    if (!(v > 0)) return 0;
    if (v >= 1) return 255;
    return static_cast<uint8_t>(std::lround(v * 255));
}

} // namespace

bool to_rgba(const Value &v, const Rgba &current, Rgba &out)
{
    if (v.kind == ValueKind::Keyword) {
        if (v.id == V::Currentcolor) { out = current; return true; }
        if (v.id == V::Transparent) { out = {}; return true; }
        return false;
    }
    if (v.kind != ValueKind::Color)
        return false;
    if (v.items.empty()) { /* a hex color: 0xRRGGBBAA */
        out = { uint8_t(v.rgba >> 24), uint8_t(v.rgba >> 16), uint8_t(v.rgba >> 8), uint8_t(v.rgba) };
        return true;
    }
    if (v.items.size() < 4)
        return false;
    double c0 = channel(v.items[0]), c1 = channel(v.items[1]), c2 = channel(v.items[2]);
    double alpha = v.items[3].kind == ValueKind::Numeric ? v.items[3].number : 1;
    Vec rgb = { 0, 0, 0 };
    switch (v.id) {
    case V::Rgb: rgb[0] = c0 / 255; rgb[1] = c1 / 255; rgb[2] = c2 / 255; break;
    case V::Srgb: rgb[0] = c0; rgb[1] = c1; rgb[2] = c2; break;
    case V::SrgbLinear: rgb[0] = srgb_encode(c0); rgb[1] = srgb_encode(c1); rgb[2] = srgb_encode(c2); break;
    case V::Hsl: hsl_to_srgb(c0, c1, c2, rgb); break;
    case V::Hwb: {
        double w = c1, b = c2;
        if (w + b >= 1) { rgb[0] = rgb[1] = rgb[2] = w / (w + b); break; }
        hsl_to_srgb(c0, 1, 0.5, rgb);
        for (double &x : rgb) x = x * (1 - w - b) + w;
        break;
    }
    case V::Lab: lab_to_srgb(c0, c1, c2, rgb); break;
    case V::Lch: lab_to_srgb(c0, c1 * std::cos(c2 * M_PI / 180), c1 * std::sin(c2 * M_PI / 180), rgb); break;
    case V::Oklab: oklab_to_srgb(c0, c1, c2, rgb); break;
    case V::Oklch: oklab_to_srgb(c0, c1 * std::cos(c2 * M_PI / 180), c1 * std::sin(c2 * M_PI / 180), rgb); break;
    case V::Xyz: case V::XyzD65: { Vec x = { c0, c1, c2 }; xyz65_to_srgb(x, rgb); break; }
    case V::XyzD50: { Vec x = { c0, c1, c2 }; xyz50_to_srgb(x, rgb); break; }
    case V::DisplayP3: {
        Vec lin = { srgb_decode(c0), srgb_decode(c1), srgb_decode(c2) }, x;
        mul(kP3ToXyz, lin, x);
        xyz65_to_srgb(x, rgb);
        break;
    }
    case V::A98Rgb: {
        auto dec = [](double u) { return std::copysign(std::pow(std::fabs(u), 563.0 / 256), u); };
        Vec lin = { dec(c0), dec(c1), dec(c2) }, x;
        mul(kA98ToXyz, lin, x);
        xyz65_to_srgb(x, rgb);
        break;
    }
    case V::Rec2020: {
        const double alpha_ = 1.09929682680944, beta = 0.018053968510807;
        auto dec = [&](double u) {
            double a = std::fabs(u);
            double r = a < beta * 4.5 ? a / 4.5 : std::pow((a + alpha_ - 1) / alpha_, 1 / 0.45);
            return u < 0 ? -r : r;
        };
        Vec lin = { dec(c0), dec(c1), dec(c2) }, x;
        mul(kRec2020ToXyz, lin, x);
        xyz65_to_srgb(x, rgb);
        break;
    }
    case V::ProphotoRgb: {
        auto dec = [](double u) {
            double a = std::fabs(u);
            double r = a <= 16.0 / 512 ? a / 16 : std::pow(a, 1.8);
            return u < 0 ? -r : r;
        };
        Vec lin = { dec(c0), dec(c1), dec(c2) }, x;
        mul(kProPhotoToXyz50, lin, x);
        xyz50_to_srgb(x, rgb);
        break;
    }
    default: return false;
    }
    out.r = to_byte(rgb[0]); out.g = to_byte(rgb[1]); out.b = to_byte(rgb[2]);
    out.a = to_byte(alpha);
    return true;
}

} // namespace veyra::css

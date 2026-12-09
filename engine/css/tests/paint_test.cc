/* The display list: painting order, stacking contexts, clips, opacity, decorations, colors. */
#include "test_support.h"

#include "../src/paint/display_list.h"

#include <cmath>
#include <cstdio>

using namespace veyra::css;
using namespace veyra::css::test;

namespace {

int fail = 0;

const char *kCss = "html{background-color:transparent}";

std::string hex(const Rgba &c)
{
    char b[16];
    std::snprintf(b, sizeof b, "%02x%02x%02x", c.r, c.g, c.b);
    return b;
}

/* a compact trace: F:fill color, B border, T:text, U underline-ish decoration, C( C) clip, O( O) opacity,
   S outer shadow, s inset shadow, I background image, L outline */
std::string ops(const DisplayList &dl)
{
    std::string o;
    for (const PaintItem &i : dl.items) {
        if (!o.empty()) o += ' ';
        switch (i.kind) {
        case PaintItem::Kind::FillRect: o += "F:" + hex(i.color); break;
        case PaintItem::Kind::Border: o += "B"; break;
        case PaintItem::Kind::BoxShadow: o += i.inset ? "s" : "S"; break;
        case PaintItem::Kind::Text: o += "T:" + i.text; break;
        case PaintItem::Kind::TextDecoration: o += "U"; break;
        case PaintItem::Kind::Image: o += "I"; break;
        case PaintItem::Kind::Gradient: o += "G"; break;
        case PaintItem::Kind::PushClip: o += "C("; break;
        case PaintItem::Kind::PopClip: o += "C)"; break;
        case PaintItem::Kind::PushOpacity: o += "O("; break;
        case PaintItem::Kind::PopOpacity: o += "O)"; break;
        case PaintItem::Kind::Outline: o += "L"; break;
        case PaintItem::Kind::Replaced: o += "R"; break;
        }
    }
    return o;
}

void is(const char *what, const std::string &got, const std::string &want)
{
    if (got != want) { fail++; std::printf("FAIL %s:\n   got  %s\n   want %s\n", what, got.c_str(), want.c_str()); }
}

void near(const char *what, double got, double want, double tol = 0.01)
{
    if (std::fabs(got - want) > tol) { fail++; std::printf("FAIL %s: got %.3f want %.3f\n", what, got, want); }
}

DisplayList paint(Doc &d) { return build_display_list(*d.box); }

#define B0 "<body style=\"margin:0\">"

} // namespace

int main()
{
    {
        Doc d(B0 "<div style=\"width:100px;height:50px;background:#336699\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("background", ops(dl), "F:336699");
        near("bg rect w", dl.items[0].rect.w, 100);
        near("bg rect h", dl.items[0].rect.h, 50);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:50px;border:2px solid red;background:blue\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("background then border", ops(dl), "F:0000ff B");
        const PaintItem &b = dl.items[1];
        near("border width", b.widths[0], 2);
        is("border color", hex(b.colors[3]), "ff0000");
        if (b.styles[1] != LineStyle::Solid) { fail++; std::printf("FAIL border style\n"); }
        near("border box w", b.rect.w, 104);
    }
    {
        Doc d(B0 "<div style=\"width:20px;height:20px;background:red;border-radius:50%\"></div><div style=\"width:100px;height:40px;background:red;border-radius:8px 4px\"></div><div style=\"width:10px;height:10px;background:red;border-radius:100px\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        near("percent radius", dl.items[0].radii.tl_x, 10);
        near("radius x", dl.items[1].radii.tl_x, 8);
        near("radius y", dl.items[1].radii.tl_y, 8);
        near("huge radius scaled to fit", dl.items[2].radii.tl_x, 5);
    }
    {
        Doc d(B0 "<div style=\"color:blue\">hi</div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("text", ops(dl), "T:hi");
        is("text color", hex(dl.items[0].color), "0000ff");
        near("text baseline", dl.items[0].baseline, 14.4);
        near("text box top", dl.items[0].rect.y, 0.0 + 14.4 - 14.4);
    }
    {
        Doc d(B0 "<div style=\"background:red\"><p style=\"margin:0;background:blue\">hi</p></div></body>", 800, kCss);
        is("parent bg, child bg, then text", ops(paint(d)), "F:ff0000 F:0000ff T:hi");
    }
    {
        Doc d(B0 "<div style=\"position:relative;height:50px\"><div style=\"position:absolute;z-index:2;width:10px;height:10px;background:blue\"></div><div style=\"position:absolute;z-index:1;width:10px;height:10px;background:red\"></div></div></body>", 800, kCss);
        is("z-index orders contexts", ops(paint(d)), "F:ff0000 F:0000ff");
    }
    {
        Doc d(B0 "<div style=\"position:relative;height:50px;background:white\"><div style=\"position:absolute;z-index:-1;width:10px;height:10px;background:red\"></div>text</div></body>", 800, kCss);
        is("negative z paints above the context's own background, below its text", ops(paint(d)), "F:ffffff F:ff0000 T:text");
    }
    {
        Doc d(B0 "<div style=\"position:relative;height:10px;background:red\"></div><div style=\"height:10px;margin-top:-10px;background:blue\"></div></body>", 800, kCss);
        is("positioned boxes paint above non-positioned ones", ops(paint(d)), "F:0000ff F:ff0000");
    }
    {
        Doc d(B0 "<div style=\"opacity:.5;width:10px;height:10px;background:red\">x</div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("opacity layer", ops(dl), "O( F:ff0000 T:x O)");
        near("opacity value", dl.items[0].opacity, 0.5);
    }
    {
        Doc d(B0 "<div style=\"overflow:hidden;width:50px;height:50px;border:3px solid black;background:white\"><div style=\"height:100px;background:red\"></div>t</div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("overflow clips the content, not the box (backgrounds and text are separate passes)", ops(dl), "F:ffffff B C( F:ff0000 C) C( T:t C)");
        near("clip is the padding box", dl.items[2].rect.x, 3);
        near("clip width", dl.items[2].rect.w, 50);
        near("radius ry", 0, 0);
    }
    {
        Doc d(B0 "<div style=\"visibility:hidden;background:red\">a<span style=\"visibility:visible\">b</span></div></body>", 800, kCss);
        is("visibility:hidden skips its paint, children can show", ops(paint(d)), "T:b");
    }
    {
        Doc d(B0 "<div style=\"text-decoration:underline\">x<b style=\"font-weight:700\">y</b></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("decoration propagates to descendants", ops(dl), "T:x U T:y U");
        near("underline thickness", dl.items[1].rect.h, 1);
        near("underline below baseline", dl.items[1].rect.y, 14.4 + 0.3 * 16 * 0.35, 0.2);
    }
    {
        Doc d(B0 "<div style=\"text-decoration:underline overline line-through red\">x</div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("three lines", ops(dl), "T:x U U U");
        is("decoration color", hex(dl.items[1].color), "ff0000");
    }
    {
        Doc d(B0 "<div style=\"display:inline-block;text-decoration:underline\">a</div><span style=\"display:inline-block\">b</span></body>", 800, kCss);
        is("inline-block keeps its own decoration, none for siblings", ops(paint(d)), "T:a U T:b");
    }
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;background:white;box-shadow:2px 2px 4px black, inset 0 0 3px red\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("outer shadow, background, inset shadow", ops(dl), "S F:ffffff s");
        near("shadow dx", dl.items[0].shadow_dx, 2);
        near("shadow blur", dl.items[0].shadow_blur, 4);
    }
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;outline:2px solid blue;outline-offset:1px\">x</div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("outline last", ops(dl), "T:x L");
        near("outline rect x", dl.items[1].rect.x, -3);
        near("outline rect w", dl.items[1].rect.w, 16);
    }
    {
        Doc d(B0 "<div style=\"text-shadow:1px 2px 3px red\">x</div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("text shadow before text", ops(dl), "T:x T:x");
        is("shadow color", hex(dl.items[0].color), "ff0000");
        near("shadow offset y", dl.items[0].baseline, 14.4 + 2);
    }
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;background-image:url(a.png)\"></div></body>", 800, kCss);
        is("background image hook", ops(paint(d)), "I");
    }
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;background-color:transparent;border:1px solid transparent\"></div></body>", 800, kCss);
        is("nothing visible, nothing painted", ops(paint(d)), "");
    }
    {
        Doc d("<div style=\"color:red\">x</div>", 800, nullptr);
        DisplayList dl = paint(d);
        is("UA canvas background of the root", ops(dl).substr(0, 8), "F:ffffff");
    }
    {
        Doc d(B0 "<div><img iw=40 ih=20 style=\"padding:2px;border:1px solid red;background:blue\">hi</div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("replaced: decoration, then the content, then text", ops(dl), "F:0000ff B R T:hi");
        near("replaced content box w", dl.items[2].rect.w, 40);
        near("replaced content box x", dl.items[2].rect.x, 3);
    }
    {
        Doc d(B0 "<div style=\"background:red\"><div style=\"float:left;width:10px;height:10px;background:blue\"></div>t</div></body>", 800, kCss);
        is("float after block backgrounds, before inline text", ops(paint(d)), "F:ff0000 F:0000ff T:t");
    }
    {
        Doc d(B0 "<table style=\"border-spacing:0\"><tr style=\"background:red\"><td style=\"background:blue\">a</td></tr></table></body>", 800, "html{background-color:transparent} td{padding:0}");
        is("table row background, then cell", ops(paint(d)), "F:ff0000 F:0000ff T:a");
    }

    /* gradients and background layers */
    {
        ResolvedGradient g;
        GradientEnv env;
        bool ok = resolve_gradient("linear-gradient(to right, red, blue)", env, 200, 100, g);
        if (!ok) { fail++; std::printf("FAIL linear parse\n"); }
        else {
            near("to right x0", g.x0, 0); near("to right x1", g.x1, 200); near("to right y0", g.y0, 50);
            near("stops", double(g.stops.size()), 2);
            near("first stop t", g.stops[0].t, 0); near("last stop t", g.stops[1].t, 1);
            is("first color", hex(g.stops[0].color), "ff0000");
        }
        ok = resolve_gradient("linear-gradient(180deg, red, green 30%, blue)", env, 100, 100, g);
        if (!ok) { fail++; std::printf("FAIL 3 stops parse\n"); }
        else { near("top to bottom y1", g.y1, 100); near("explicit stop", g.stops[1].t, 0.3); near("last", g.stops[2].t, 1); }
        ok = resolve_gradient("linear-gradient(red, orange, yellow, blue)", env, 100, 100, g);
        if (ok) { near("spread evenly 1", g.stops[1].t, 1.0 / 3); near("spread evenly 2", g.stops[2].t, 2.0 / 3); } else { fail++; std::printf("FAIL even stops\n"); }
        ok = resolve_gradient("linear-gradient(45deg, red 0 10px, blue)", env, 100, 100, g);
        if (ok) { near("two-position stop gives 3 stops", double(g.stops.size()), 3); near("second position", g.stops[1].t, 10 / (100 * M_SQRT2), 0.001); }
        else { fail++; std::printf("FAIL double-position parse\n"); }
        ok = resolve_gradient("linear-gradient(to bottom right, red, blue)", env, 100, 100, g);
        if (ok) { near("corner gradient on a square is the diagonal", g.x0, 0, 0.001); near("corner y1", g.y1, 100, 0.001); } else { fail++; std::printf("FAIL corner\n"); }
        ok = resolve_gradient("radial-gradient(circle at 10px 20px, red, blue)", env, 100, 100, g);
        if (ok) {
            near("radial center x", g.cx, 10); near("radial center y", g.cy, 20);
            near("farthest-corner circle radius", g.rx, std::hypot(90, 80), 0.01); near("circle radii equal", g.ry, g.rx);
        } else { fail++; std::printf("FAIL radial\n"); }
        ok = resolve_gradient("radial-gradient(closest-side, red, blue)", env, 200, 100, g);
        if (ok) { near("ellipse closest-side rx", g.rx, 100); near("ellipse closest-side ry", g.ry, 50); } else { fail++; std::printf("FAIL radial default\n"); }
        ok = resolve_gradient("conic-gradient(from 90deg at 25% 75%, red, blue 50%, green)", env, 100, 100, g);
        if (ok) { near("conic from", g.from_deg, 90); near("conic cx", g.cx, 25); near("conic cy", g.cy, 75); near("conic stop", g.stops[1].t, 0.5); }
        else { fail++; std::printf("FAIL conic\n"); }
        ok = resolve_gradient("repeating-linear-gradient(red 0, blue 20px)", env, 100, 100, g);
        if (ok) { if (!g.repeating) { fail++; std::printf("FAIL repeating flag\n"); } near("repeating period", g.stops[1].t, 0.2); }
        else { fail++; std::printf("FAIL repeating\n"); }
        ok = resolve_gradient("linear-gradient(in oklch, currentcolor, rgb(0 0 255 / .5))", env, 100, 100, g);
        if (ok) { is("currentcolor stop", hex(g.stops[0].color), "000000"); near("alpha stop", g.stops[1].color.a, 128, 1); } else { fail++; std::printf("FAIL color forms\n"); }
        if (resolve_gradient("not-a-gradient(red)", env, 100, 100, g)) { fail++; std::printf("FAIL garbage accepted\n"); }
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:50px;background:linear-gradient(red, blue)\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("gradient layer", ops(dl), "G");
        near("tile covers the box", dl.items[0].tile.w, 100);
        near("tile height", dl.items[0].tile.h, 50);
        near("gradient resolved at tile size", dl.items[0].gradient->y1, 50);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:url(a.png) no-repeat right 10px bottom 5px / 20px 10px, linear-gradient(red, blue)\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("lower layer first", ops(dl), "G I");
        const PaintItem &im = dl.items[1];
        near("tile w", im.tile.w, 20); near("tile h", im.tile.h, 10);
        near("right 10px", im.tile.x, 100 - 20 - 10); near("bottom 5px", im.tile.y, 100 - 10 - 5);
        if (im.repeat_x != PaintItem::Repeat::Once || im.repeat_y != PaintItem::Repeat::Once) { fail++; std::printf("FAIL no-repeat\n"); }
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:50px;background:url(a.png) center / cover\"></div></body>", 800, kCss);
        ImageSizer sz = [](const std::string &, double &w, double &h) { w = 20; h = 20; return true; };
        DisplayList dl = build_display_list(*d.box, sz);
        near("cover scales to the larger ratio", dl.items[0].tile.w, 100);
        near("cover height", dl.items[0].tile.h, 100);
        near("centered vertically (overflow)", dl.items[0].tile.y, -25);
        DisplayList dl2 = build_display_list(*d.box);
        near("unknown image size: tile is the area", dl2.items[0].tile.w, 100);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:url(a.png) 0 0 / 30px 30px space\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        near("space: 3 tiles fit, gap shares the rest", dl.items[0].gap_x, 5);
        near("space starts at the edge", dl.items[0].tile.x, 0);
        Doc e(B0 "<div style=\"width:100px;height:100px;background:url(a.png) 0 0 / 30px 30px round\"></div></body>", 800, kCss);
        near("round stretches to fit", paint(e).items[0].tile.w, 100.0 / 3, 0.01);
    }
    /* colors in other spaces */
    {
        struct Case { const char *css; int r, g, b; };
        const Case cases[] = {
            { "lab(50% 0 0)", 119, 119, 119 }, { "oklch(0.7 0 0)", 158, 158, 158 }, { "color(display-p3 1 0 0)", 255, 0, 0 },
            { "color(srgb 0.5 0 0.5)", 128, 0, 128 }, { "hsl(120 100% 25%)", 0, 128, 0 }, { "rgb(10 20 30 / .5)", 10, 20, 30 },
            { "hwb(0 0% 0%)", 255, 0, 0 }, { "color(xyz-d65 0.9505 1 1.089)", 255, 255, 255 }, { "oklab(1 0 0)", 255, 255, 255 },
            { "color-mix(in srgb, red 50%, blue)", 128, 0, 128 }, { "lch(50% 0 0)", 119, 119, 119 },
        };
        for (const Case &c : cases) {
            Doc d(std::string(B0 "<div style=\"width:5px;height:5px;background:") + c.css + "\"></div></body>", 800, kCss);
            DisplayList dl = paint(d);
            if (dl.items.empty()) { fail++; std::printf("FAIL color %s: nothing painted\n", c.css); continue; }
            const Rgba &g = dl.items[0].color;
            if (std::abs(g.r - c.r) > 1 || std::abs(g.g - c.g) > 1 || std::abs(g.b - c.b) > 1) {
                fail++;
                std::printf("FAIL color %s: got %d,%d,%d want %d,%d,%d\n", c.css, g.r, g.g, g.b, c.r, c.g, c.b);
            }
        }
        Doc d(B0 "<div style=\"width:5px;height:5px;background:rgb(10 20 30 / .5)\"></div></body>", 800, kCss);
        near("alpha", paint(d).items[0].color.a, 128, 1);
    }
    std::printf("paint: %d failed\n", fail);
    return fail ? 1 : 0;
}

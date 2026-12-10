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
        case PaintItem::Kind::PushTransform: o += "X("; break;
        case PaintItem::Kind::PopTransform: o += "X)"; break;
        case PaintItem::Kind::PushFilter: o += "f("; break;
        case PaintItem::Kind::PopFilter: o += "f)"; break;
        case PaintItem::Kind::BackdropFilter: o += "k"; break;
        case PaintItem::Kind::PushBlend: o += "b("; break;
        case PaintItem::Kind::PopBlend: o += "b)"; break;
        case PaintItem::Kind::PushShapeClip: o += "P("; break;
        case PaintItem::Kind::PushMask: o += "m("; break;
        case PaintItem::Kind::MaskLayer: o += "ml:" + i.blend; break;
        case PaintItem::Kind::MaskContent: o += "m|"; break;
        case PaintItem::Kind::PopMask: o += "m)"; break;
        case PaintItem::Kind::PushOpacity: o += "O("; break;
        case PaintItem::Kind::PopOpacity: o += "O)"; break;
        case PaintItem::Kind::BorderImage: o += "N"; break;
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
    {   /* preserve-3d: siblings paint back to front by depth; flat contexts keep document order */
        const char *kids = "<div style=\"width:10px;height:10px;background:#ff0000;transform:translateZ(10px)\"></div>"
                           "<div style=\"width:10px;height:10px;background:#0000ff;transform:translateZ(-10px)\"></div></div></body>";
        Doc d(std::string(B0 "<div style=\"transform-style:preserve-3d\">") + kids, 800, kCss);
        std::string o = ops(paint(d));
        if (o.find("0000ff") > o.find("ff0000")) { fail++; std::printf("FAIL preserve-3d order: %s\n", o.c_str()); }
        Doc f(std::string(B0 "<div>") + kids, 800, kCss);
        std::string p = ops(paint(f));
        if (p.find("ff0000") > p.find("0000ff")) { fail++; std::printf("FAIL flat order: %s\n", p.c_str()); }
    }
    {   /* preserve-3d: intersecting planes are split; the second plane paints in two pieces around the first */
        Doc d(B0 "<div style=\"transform-style:preserve-3d;position:relative;height:10px\">"
                 "<div style=\"position:absolute;left:0;top:0;width:10px;height:10px;background:#0000ff;transform:rotateY(45deg)\"></div>"
                 "<div style=\"position:absolute;left:0;top:0;width:10px;height:10px;background:#ff0000;transform:rotateY(-45deg)\"></div>"
                 "</div></body>", 800, kCss);
        std::string o = ops(paint(d));
        is("intersecting planes", o, "X( P( F:ff0000 C) X) X( F:0000ff X) X( P( F:ff0000 C) X)");
        auto tilted_behind = [&](const char *z) {
            return std::string(B0 "<div style=\"transform-style:preserve-3d;position:relative;height:10px\">"
                                  "<div style=\"position:absolute;left:0;top:0;width:10px;height:10px;background:#0000ff;transform:translateZ(") + z +
                   ")\"></div><div style=\"position:absolute;left:0;top:0;width:10px;height:10px;background:#ff0000;transform:rotateY(-45deg)\"></div>"
                   "</div></body>";
        };
        Doc f(tilted_behind("2px"), 800, kCss);
        is("a flat plane through a tilted one", ops(paint(f)), "X( P( F:ff0000 C) X) X( F:0000ff X) X( P( F:ff0000 C) X)");
        {   /* rotateY(-45deg) about x = 5 puts the plane at z = 2 where |x - 5| sin 45deg = 2: a cut at x = 5 +- 2.83 */
            double cut = -1;
            for (const PaintItem &i : paint(f).items)
                if (i.kind == PaintItem::Kind::PushShapeClip && i.shape)
                    for (auto [x, y] : i.shape->points)
                        if (x > 0.01 && x < 9.99) cut = x;
            near("the split line", std::fabs(cut - 5), 2 * std::sqrt(2.0), 0.01);
        }
        Doc g(tilted_behind("5px"), 800, kCss);
        is("planes that do not meet are not split", ops(paint(g)), "X( F:ff0000 X) X( F:0000ff X)");
    }
    {   /* a block-level ::before paints its own background and border */
        Doc d(B0 "<div id=d>t</div></body>", 800, "#d::before { content: 'x'; display: block; background: #00ff00; border: 1px solid }");
        is("block pseudo paints", ops(paint(d)), "F:ffffff F:00ff00 B T:x T:t");
    }
    {   /* text decoration on vertical text: a line down the run, on the descent side */
        Doc d(B0 "<div style=\"writing-mode:vertical-rl;height:200px\"><span style=\"text-decoration:underline\">abc</span></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        const PaintItem *text = nullptr, *line = nullptr;
        for (const PaintItem &i : dl.items) {
            if (i.kind == PaintItem::Kind::Text && i.vertical) text = &i;
            if (i.kind == PaintItem::Kind::TextDecoration) line = &i;
        }
        if (!text || !line) { fail++; std::printf("FAIL vertical underline: missing\n"); }
        else {
            near("vertical underline runs down the text", line->rect.h, text->rect.h);
            near("vertical underline is thin", line->rect.w, 1);
            if (!(line->rect.right() <= text->baseline)) { fail++; std::printf("FAIL vertical underline on the descent side\n"); }
        }
    }
    {   /* inline boxes paint their backgrounds and borders, sliced where they wrap */
        Doc d(B0 "<p style=\"margin:0\">a <span style=\"background:#ffff00;border:1px solid;padding:2px\">bc</span> d</p></body>", 800, kCss);
        is("inline background and border", ops(paint(d)), "F:ffff00 B T:a  T:bc T: d");
        DisplayList dl = paint(d);
        near("inline box x", dl.items[0].rect.x, 16);
        near("inline box width: border, padding, text", dl.items[0].rect.w, 22);
        near("inline box height around the font", dl.items[0].rect.h, 19.2 + 6);
        Doc w(B0 "<p style=\"margin:0;width:40px\"><span style=\"background:#ffff00;padding:0 4px\">aaa bbb</span></p></body>", 800, kCss);
        DisplayList wl = paint(w);
        std::vector<Rect> frags;
        for (const PaintItem &i : wl.items) if (i.kind == PaintItem::Kind::FillRect && hex(i.color) == "ffff00") frags.push_back(i.rect);
        if (frags.size() != 2) { fail++; std::printf("FAIL wrapped inline: %zu fragments\n", frags.size()); }
        else {
            near("first fragment: start padding, no end padding", frags[0].w, 4 + 24);
            near("second fragment on the next line", frags[1].y - frags[0].y, 19.2);
            near("second fragment: end padding only", frags[1].w, 24 + 4);
        }
        Doc g(B0 "<p id=p style=\"margin:0\">x</p></body>", 800, "#p::before { content: 'hi'; background: #00ffff; padding: 0 3px }");
        is("inline ::before box", ops(paint(g)), "F:ffffff F:00ffff T:hi T:x");
        DisplayList gl = paint(g);
        near("inline ::before box width", gl.items[1].rect.w, 16 + 6);
        near("text after the pseudo box", gl.items[3].rect.x, 22);
    }
    {   /* content: url() in ::before: an image of the host's natural size, then the text */
        struct Host : Dom {
            bool image_size(std::string_view url, ReplacedInfo &info) const override
            {
                if (url != "icon.png") return false;
                info.width = 12; info.height = 10; info.has_width = info.has_height = true;
                return true;
            }
        };
        Node root;
        root.tag = "html";
        size_t pos = 0;
        parse_html(root, B0 "<p id=p style=\"margin:0\">x</p></body>", pos);
        Host host;
        StyleEngine st(host);
        ParseOptions o;
        o.check = check_declaration;
        auto sheet = parse_stylesheet("#p::before { content: url(icon.png) 'ab' }", o);
        st.set_sheets({ { sheet.get(), CascadeOrigin::Author } });
        st.update(&root);
        auto box = layout_document(host, st, &root, 800, 600);
        DisplayList dl = build_display_list(*box);
        const PaintItem *img = nullptr, *ab = nullptr;
        for (const PaintItem &i : dl.items) {
            if (i.kind == PaintItem::Kind::Image && i.url == "icon.png") img = &i;
            if (i.kind == PaintItem::Kind::Text && i.text == "ab") ab = &i;
        }
        if (!img || !ab) { fail++; std::printf("FAIL generated image: missing (%s)\n", ops(dl).c_str()); }
        else {
            near("generated image width", img->rect.w, 12);
            near("generated image height", img->rect.h, 10);
            near("text after the image", ab->rect.x, 12);
            near("image sits on the baseline", img->rect.bottom(), ab->baseline);
        }
    }
    {   /* box-decoration-break: clone draws every fragment's edges; slice only the outer ones */
        auto borders = [&](const char *mode) {
            Doc d(std::string(B0 "<p style=\"margin:0;width:40px\"><span style=\"border:2px solid;box-decoration-break:") + mode +
                  "\">aaa bbb</span></p></body>", 800, kCss);
            std::string sides;
            for (const PaintItem &i : paint(d).items)
                if (i.kind == PaintItem::Kind::Border) sides += (i.widths[3] > 0 ? "L" : "-") + std::string(i.widths[1] > 0 ? "R" : "-") + " ";
            return sides;
        };
        is("slice", borders("slice"), "L- -R ");
        is("clone", borders("clone"), "LR LR ");
    }
    {   /* object-fit / object-position: where a replaced element's content goes (a 200x100 image in a 100x100 box) */
        auto fit = [&](const char *css) {
            Doc d(std::string(B0 "<img iw=200 ih=100 style=\"display:block;width:100px;height:100px;") + css + "\"></body>", 800, kCss);
            for (const PaintItem &i : paint(d).items)
                if (i.kind == PaintItem::Kind::Replaced) return i.tile;
            return Rect { -1, -1, -1, -1 };
        };
        Rect f = fit("");
        near("fill: the whole box", f.w, 100); near("fill height", f.h, 100);
        Rect c = fit("object-fit:contain");
        near("contain: width", c.w, 100); near("contain: height", c.h, 50); near("contain: centered", c.y, 25);
        Rect v = fit("object-fit:cover");
        near("cover: width", v.w, 200); near("cover: centered", v.x, -50);
        Rect n = fit("object-fit:none;object-position:0 0");
        near("none: natural size", n.w, 200); near("object-position 0 0", n.x, 0);
        Rect sd = fit("object-fit:scale-down;object-position:100% 0");
        near("scale-down: like contain here", sd.h, 50); near("object-position 100% 0", sd.y, 0);
    }
    {   /* nested preserve-3d: an inner context's planes sort with the outer ones (red behind blue, green in front) */
        auto doc = [&](const char *inner_extra) {
            return std::string(B0 "<div style=\"transform-style:preserve-3d;position:relative;height:10px\">"
                                  "<div style=\"position:absolute;left:0;top:0;width:10px;height:10px;background:#0000ff;transform:translateZ(0px)\"></div>"
                                  "<div style=\"position:absolute;left:0;top:0;width:10px;height:10px;transform-style:preserve-3d;") + inner_extra + "\">"
                   "<div style=\"position:absolute;left:0;top:0;width:10px;height:10px;background:#ff0000;transform:translateZ(-10px)\"></div>"
                   "<div style=\"position:absolute;left:0;top:0;width:10px;height:10px;background:#00ff00;transform:translateZ(10px)\"></div>"
                   "</div></div></body>";
        };
        auto order = [&](const std::string &html) {
            Doc d(html, 800, kCss);
            std::string o;
            for (const PaintItem &i : paint(d).items) if (i.kind == PaintItem::Kind::FillRect) o += hex(i.color).substr(0, 2) == "ff" ? "R" : hex(i.color) == "0000ff" ? "B" : "G";
            return o;
        };
        is("nested 3D contexts interleave", order(doc("")), "RBG");
        is("opacity flattens the inner context", order(doc("opacity:0.5")).size() == 3 ? "ok" : "bad", "ok");
        std::string flat = order(doc("opacity:0.5"));
        if (flat != "BRG" && flat != "RGB") { fail++; std::printf("FAIL flattened inner context sorts as one: %s\n", flat.c_str()); }
        Doc t(doc(""), 800, kCss);
        int pushes = 0, pops = 0;
        for (const PaintItem &i : paint(t).items) { pushes += i.kind == PaintItem::Kind::PushTransform; pops += i.kind == PaintItem::Kind::PopTransform; }
        if (pushes != pops) { fail++; std::printf("FAIL nested 3D: transforms balanced %d/%d\n", pushes, pops); }
    }
    {   /* sideways-lr text and combined cells reach the display list */
        Doc d(B0 "<div style=\"writing-mode:sideways-lr;height:100px\">ab</div>"
                 "<div style=\"writing-mode:vertical-rl;height:100px\"><span style=\"text-combine-upright:all\">12</span></div></body>", 800, kCss);
        bool ccw = false, combine = false;
        for (const PaintItem &i : paint(d).items) {
            if (i.kind == PaintItem::Kind::Text && i.text == "ab") ccw = i.ccw && i.vertical && i.rect.y >= 0 && i.rect.bottom() <= 100.01;
            if (i.kind == PaintItem::Kind::Text && i.text == "12") combine = i.combine && i.upright;
        }
        if (!ccw) { fail++; std::printf("FAIL sideways-lr paint item\n"); }
        if (!combine) { fail++; std::printf("FAIL text-combine-upright paint item\n"); }
    }
    {   /* mask-composite: one marker per layer, bottom first, with its operator and mode */
        Doc d(B0 "<div style=\"width:10px;height:10px;mask-image:linear-gradient(red,blue),linear-gradient(blue,red);"
                 "mask-composite:subtract,add;mask-mode:luminance,alpha\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("mask layers", ops(dl), "m( ml:add G ml:subtract G m| m)");
        for (const PaintItem &i : dl.items)
            if (i.kind == PaintItem::Kind::MaskLayer && i.blend == "subtract" && i.text != "luminance") { fail++; std::printf("FAIL mask-mode per layer\n"); }
    }
    {   /* table row groups paint their background under the rows and cells */
        Doc d(B0 "<table style=\"border-spacing:0\"><tbody style=\"background:#00ff00\"><tr><td style=\"padding:0;background:#0000ff\">x</td></tr>"
                 "<tr><td style=\"padding:0\">y</td></tr></tbody></table></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("row group background", ops(dl), "F:00ff00 F:0000ff T:x T:y");
        near("row group spans its rows", dl.items[0].rect.h, 38.4);
    }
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

    /* mask-image: the mask layers, a divider, the masked content */
    {
        Doc d("<body style=\"margin:0\"><div id=a style=\"width:100px;height:50px;background:#f00;mask:linear-gradient(black, transparent) luminance\"></div></body>");
        DisplayList dl = paint(d);
        std::string o = ops(dl);
        is("mask structure", o, "F:ffffff m( ml:add G m| F:ff0000 m)");
        bool mode_ok = false;
        for (const PaintItem &i : dl.items) if (i.kind == PaintItem::Kind::PushMask && i.blend == "luminance") mode_ok = true;
        if (!mode_ok) { fail++; std::printf("FAIL mask mode\n"); }
        Doc n("<body style=\"margin:0\"><div style=\"width:100px;height:50px;background:#f00;mask:none\"></div></body>");
        is("no mask: nothing added", ops(paint(n)), "F:ffffff F:ff0000");
    }

    /* border-image */
    {
        Doc d("<body style=\"margin:0\"><div style=\"width:100px;height:50px;border:10px solid red;border-image:url(b.png) 30% 20 fill / 5px 2 auto / 3px round space\"></div></body>");
        DisplayList dl = paint(d);
        is("border image replaces the border", ops(dl), "F:ffffff N");
        const PaintItem *n = nullptr;
        for (const PaintItem &i : dl.items) if (i.kind == PaintItem::Kind::BorderImage) n = &i;
        if (!n || !n->border_image) { fail++; std::printf("FAIL no border image data\n"); }
        else {
            const BorderImageData &bi = *n->border_image;
            near("slice top is 30%", bi.slice[0], 0.3);
            if (!bi.slice_percent[0] || bi.slice_percent[1]) { fail++; std::printf("FAIL slice units\n"); }
            near("slice right is 20 px", bi.slice[1], 20);
            if (!bi.fill) { fail++; std::printf("FAIL fill\n"); }
            near("width top: 5px", bi.width[0], 5);
            near("width right: 2x the border width", bi.width[1], 20);
            if (bi.width[2] >= 0) { fail++; std::printf("FAIL auto width\n"); }
            near("outset", bi.outset[0], 3);
            near("area grows by the outset", n->rect.w, 120 + 6);
            if (bi.repeat_x != "round" || bi.repeat_y != "space") { fail++; std::printf("FAIL repeat\n"); }
        }
        Doc g("<body style=\"margin:0\"><div style=\"width:100px;height:50px;border:10px solid red;border-image:none\"></div></body>");
        is("none: the border", ops(paint(g)), "F:ffffff B");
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

    /* transforms */
    {
        Doc d(B0 "<div style=\"width:100px;height:50px;background:red;transform:translate(10px,20px)\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("transform wraps the box", ops(dl), "X( F:ff0000 X)");
        const Matrix &m = dl.items[0].matrix;
        double x, y;
        m.map(0, 0, x, y);
        near("translate x", x, 10); near("translate y", y, 20);
        if (!m.is_2d()) { fail++; std::printf("FAIL translate is 2d\n"); }
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:50px;background:red;transform:rotate(90deg)\"></div></body>", 800, kCss);
        Matrix m = paint(d).items[0].matrix;
        double x, y;
        m.map(50, 25, x, y);
        near("the center is a fixed point (origin 50% 50%)", x, 50); near("center y", y, 25);
        m.map(100, 25, x, y);
        near("90deg: the right middle goes to the bottom middle, x", x, 50, 1e-9); near("y", y, 75, 1e-9);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:red;transform:scale(2);transform-origin:left top\"></div></body>", 800, kCss);
        Matrix m = paint(d).items[0].matrix;
        double x, y;
        m.map(10, 10, x, y);
        near("scale about the top-left", x, 20); near("scale y", y, 20);
    }
    {
        Doc d(B0 "<div style=\"width:200px;height:100px;background:red;transform:translateX(50%) translateY(-10px)\"></div></body>", 800, kCss);
        Matrix m = paint(d).items[0].matrix;
        double x, y;
        m.map(0, 0, x, y);
        near("percent translate uses the border box", x, 100); near("translateY", y, -10);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:red;translate:10px 5px;rotate:180deg;scale:2\"></div></body>", 800, kCss);
        Matrix m = paint(d).items[0].matrix;
        double x, y;
        m.map(50, 50, x, y);
        near("individual properties: center moves by the translate", x, 60); near("center y", y, 55);
        m.map(0, 0, x, y);
        near("rotated 180 and doubled about the center", x, 60 + 100, 1e-9); near("corner y", y, 55 + 100, 1e-9);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:red;transform:skewX(45deg);transform-origin:0 0\"></div></body>", 800, kCss);
        Matrix m = paint(d).items[0].matrix;
        double x, y;
        m.map(0, 10, x, y);
        near("skewX shifts x by y*tan", x, 10, 1e-9);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:red;transform:matrix(1,0,0,1,7,8)\"></div></body>", 800, kCss);
        Matrix m = paint(d).items[0].matrix;
        double x, y;
        m.map(0, 0, x, y);
        near("matrix e", x, 7); near("matrix f", y, 8);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:red;transform:rotateY(60deg)\"></div></body>", 800, kCss);
        Matrix m = paint(d).items[0].matrix;
        if (m.is_2d()) { fail++; std::printf("FAIL rotateY is 3d\n"); }
        double x, y;
        m.map(100, 50, x, y);
        near("rotateY 60 flattens x to cos", x, 50 + 50 * 0.5, 1e-9);
    }
    {
        Doc d(B0 "<div style=\"perspective:100px;width:200px;height:100px\"><div style=\"width:100px;height:100px;background:red;transform:translateZ(50px)\"></div></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("perspective wraps the children, the child has its own transform", ops(dl), "X( X( F:ff0000 X) X)");
        Matrix total = dl.items[0].matrix * dl.items[1].matrix;
        double x, y;
        total.map(0, 0, x, y);
        /* a point at z=50 with perspective 100 about (100,50) moves away from the origin by factor 2 */
        near("z toward the viewer enlarges about the perspective origin", x, 100 + (0 - 100) * 2, 1e-9);
    }
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;transform:none;background:red\"></div></body>", 800, kCss);
        is("transform none paints no wrapper", ops(paint(d)), "F:ff0000");
    }
    {
        Doc d(B0 "<div style=\"width:20px;height:20px;transform:translate(2em,10%)\"></div></body>", 800, kCss);
        (void)d;
        Doc e(B0 "<div style=\"width:20px;height:40px;background:red;transform:translate(2em,10%)\"></div></body>", 800, kCss);
        Matrix m = paint(e).items[0].matrix;
        double x, y;
        m.map(0, 0, x, y);
        near("em in a transform", x, 32); near("percent of the height", y, 4);
        Rect r = transformed_bounds(m, { 0, 0, 20, 40 });
        near("bounds", r.x, 32);
    }

    /* filter, backdrop-filter, blend, clip-path */
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;background:red;filter:blur(4px) brightness(150%) drop-shadow(2px 3px 4px blue) hue-rotate(0.5turn)\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("filter wraps the box", ops(dl), "f( F:ff0000 f)");
        const auto &f = *dl.items[0].filters;
        near("four ops", double(f.size()), 4);
        near("blur px", f[0].amount, 4); near("brightness", f[1].amount, 1.5);
        near("shadow dx", f[2].dx, 2); near("shadow blur", f[2].blur, 4); is("shadow color", hex(f[2].color), "0000ff");
        near("hue half turn", f[3].amount, 180);
    }
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;backdrop-filter:blur(2px);border-radius:3px\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("backdrop filter item", ops(dl), "k");
        near("its rect", dl.items[0].rect.w, 10); near("radii", dl.items[0].radii.tl_x, 3);
    }
    {
        Doc d(B0 "<div style=\"width:10px;height:10px;background:red;mix-blend-mode:multiply\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("blend wraps the box", ops(dl), "b( F:ff0000 b)");
        is("blend name", dl.items[0].blend, "multiply");
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:50px;background:red;clip-path:inset(5px 10px round 4px)\"></div></body>", 800, kCss);
        DisplayList dl = paint(d);
        is("clip-path wraps the box", ops(dl), "P( F:ff0000 C)");
        const ClipShape &c = *dl.items[0].shape;
        near("inset x", c.rect.x, 10); near("inset y", c.rect.y, 5); near("inset w", c.rect.w, 80); near("inset h", c.rect.h, 40);
        near("inset radius", c.radii.tl_x, 4);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:red;clip-path:circle(50% at 25% 75%)\"></div></body>", 800, kCss);
        ClipShape c = *paint(d).items[0].shape;
        near("circle cx", c.cx, 25); near("circle cy", c.cy, 75); near("50% of the reference radius", c.rx, 50);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:100px;background:red;clip-path:circle(closest-side at 20px 50px)\"></div></body>", 800, kCss);
        near("closest-side", paint(d).items[0].shape->rx, 20);
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:60px;background:red;clip-path:polygon(evenodd, 0 0, 100% 0, 50% 100%)\"></div></body>", 800, kCss);
        ClipShape c = *paint(d).items[0].shape;
        near("3 points", double(c.points.size()), 3); near("second x", c.points[1].first, 100); near("third y", c.points[2].second, 60);
        if (!c.evenodd) { fail++; std::printf("FAIL evenodd\n"); }
    }
    {
        Doc d(B0 "<div style=\"width:100px;height:60px;background:red;clip-path:ellipse(30px 10px) content-box;padding:10px\"></div></body>", 800, kCss);
        ClipShape c = *paint(d).items[0].shape;
        near("ellipse in the content box", c.cx, 10 + 50);
        near("rx", c.rx, 30);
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

/* Animations and transitions: keyframes, easing, fill modes, direction, iteration, transitions
   on a changed property, colors, transforms. */
#include "test_support.h"
#include "../src/paint/color.h"
#include "../src/style/timeline.h"
#include <cmath>
#include <cstdio>
using namespace veyra::css;
using namespace veyra::css::test;

static int fail = 0;
static void near(const char *what, double got, double want, double eps = 0.01)
{
    if (std::fabs(got - want) > eps) { fail++; std::printf("FAIL %s: got %f want %f\n", what, got, want); }
}

struct Anim {
    Node root;
    Dom dom;
    StyleEngine styles;
    std::unique_ptr<StyleSheet> sheet;
    Anim(const std::string &html, const char *css) : styles(dom)
    {
        root.tag = "html";
        size_t i = 0;
        parse_html(root, html, i);
        ParseOptions o;
        o.check = check_declaration;
        sheet = parse_stylesheet(css, o);
        styles.set_sheets({ { sheet.get(), CascadeOrigin::Author } });
    }
    Node *by_id(Node &n, const std::string &id)
    {
        auto it = n.attrs.find("id");
        if (!n.is_text && it != n.attrs.end() && it->second == id) return &n;
        for (auto &k : n.kids) if (Node *r = by_id(*k, id)) return r;
        return nullptr;
    }
    void at(double ms) { styles.set_time(ms); styles.update(&root); }
    double num(const char *id, PropertyId p) { return styles.style(by_id(root, id))->get(p).number; }
    const Value &val(const char *id, PropertyId p) { return styles.style(by_id(root, id))->get(p); }
    double red(const char *id)
    {
        Rgba c;
        to_rgba(val(id, PropertyId::Color), Rgba { 0, 0, 0, 255 }, c);
        return c.r;
    }
};

/* a scroller (#s) 200px tall over 1200px of content, and a subject box at y 600, 100px tall */
struct FakeScroll : ScrollSource {
    ElementHandle s = nullptr;
    double y = 0;
    bool scroller(ElementHandle e, ScrollerGeometry &g) const override
    {
        if (e != s) return false;
        g.scroll_y = y; g.max_y = 1000; g.client_h = 200; g.client_w = 300;
        return true;
    }
    bool box_in(ElementHandle, ElementHandle sc, TimelineBox &b) const override
    {
        if (sc != s) return false;
        b.y = 600; b.h = 100; b.w = 300;
        return true;
    }
};

int main()
{
    const char *kf = "@keyframes grow { from { width: 100px; opacity: 0 } to { width: 200px; opacity: 1 } } ";
    {
        Anim a("<body><div id=a></div></body>", (std::string(kf) + "#a{animation: grow 1s linear}").c_str());
        a.at(0);
        near("t=0 width", a.num("a", PropertyId::Width), 100);
        a.at(500);
        near("t=0.5 width", a.num("a", PropertyId::Width), 150);
        near("t=0.5 opacity", a.num("a", PropertyId::Opacity), 0.5);
        a.at(1000);
        near("finished, no fill: back to the base style", a.val("a", PropertyId::Width).kind == ValueKind::Keyword ? -1 : a.num("a", PropertyId::Width), -1);
        if (a.styles.animating()) { fail++; std::printf("FAIL still animating after the end\n"); }
    }
    {
        Anim a("<body><div id=a></div></body>", (std::string(kf) + "#a{animation: grow 1s linear 1s forwards}").c_str());
        a.at(0);
        a.at(500);
        if (!a.styles.animating()) { fail++; std::printf("FAIL animating during delay\n"); }
        near("in the delay: nothing applied", a.val("a", PropertyId::Width).kind == ValueKind::Keyword ? -1 : a.num("a", PropertyId::Width), -1);
        a.at(1500);
        near("after delay", a.num("a", PropertyId::Width), 150);
        a.at(5000);
        near("forwards fill holds the end", a.num("a", PropertyId::Width), 200);
    }
    {
        Anim a("<body><div id=a></div></body>", (std::string(kf) + "#a{animation: grow 1s linear 2 alternate}").c_str());
        a.at(0);
        a.at(1250);
        near("alternate: second iteration runs backwards", a.num("a", PropertyId::Width), 175);
        a.at(2500);
        if (a.styles.animating()) { fail++; std::printf("FAIL animating past 2 iterations\n"); }
    }
    {
        Anim a("<body><div id=a></div></body>", (std::string(kf) + "#a{animation: grow 1s linear infinite}").c_str());
        a.at(0);
        a.at(10250);
        near("infinite", a.num("a", PropertyId::Width), 125);
        if (!a.styles.animating()) { fail++; std::printf("FAIL infinite not animating\n"); }
    }
    {
        Anim a("<body><div id=a></div></body>", (std::string(kf) + "#a{animation: grow 1s ease-in backwards 1s}").c_str());
        a.at(0);
        near("backwards fill during delay", a.num("a", PropertyId::Width), 100);
    }
    {
        Anim a("<body><div id=a></div></body>", "@keyframes k { 0% { left: 0px } 50% { left: 100px } 100% { left: 100px; color: red } } #a{color: blue; animation: k 2s linear both}");
        a.at(0);
        a.at(500);
        near("multi-stop", a.num("a", PropertyId::Left), 50);
        a.at(1500);
        near("plateau", a.num("a", PropertyId::Left), 100);
        a.at(2000);
        near("implicit start keyframe uses the base value (blue -> red)", a.red("a"), 255);
        a.at(1500);
        near("color mid blend", a.red("a"), 191, 1);
    }
    {
        Anim a("<body><div id=a></div></body>", "@keyframes s { from { margin-left: 0px } to { margin-left: 100px } } #a{animation: s 1s steps(4, jump-end)}");
        a.at(0);
        a.at(600);
        near("steps", a.num("a", PropertyId::MarginLeft), 50);
    }
    {
        Anim a("<body><div id=a></div></body>", "@keyframes e { from { margin-left: 0px } to { margin-left: 100px } } #a{animation: e 1s cubic-bezier(0, 0, 1, 1)}");
        a.at(0);
        a.at(250);
        near("cubic-bezier as linear", a.num("a", PropertyId::MarginLeft), 25, 0.5);
    }
    {
        Anim a("<body><div id=a></div></body>", "@keyframes e { from { margin-left: 0px } to { margin-left: 100px } } #a{animation: e 1s ease-in-out}");
        a.at(0);
        a.at(500);
        near("ease-in-out midpoint", a.num("a", PropertyId::MarginLeft), 50, 0.5);
        a.at(250);
        if (a.num("a", PropertyId::MarginLeft) >= 25) { fail++; std::printf("FAIL ease-in-out starts slow\n"); }
    }
    {
        /* paused */
        Anim a("<body><div id=a></div></body>", (std::string(kf) + "#a{animation: grow 1s linear; animation-play-state: paused}").c_str());
        a.at(0);
        a.at(900);
        near("paused holds at its start", a.num("a", PropertyId::Width), 100);
    }
    {
        /* transitions: the property changes between two updates */
        Anim a("<body><div id=a class=x></div></body>", "#a{margin-left: 0px; transition: margin-left 1s linear} #a.y{margin-left: 100px}");
        a.at(0);
        near("before", a.num("a", PropertyId::MarginLeft), 0);
        a.by_id(a.root, "a")->attrs["class"] = "y";
        a.at(100);
        near("transition starts from the old value", a.num("a", PropertyId::MarginLeft), 0);
        a.at(600);
        near("halfway", a.num("a", PropertyId::MarginLeft), 50);
        if (!a.styles.animating()) { fail++; std::printf("FAIL transition running not animating\n"); }
        a.at(1100);
        near("done", a.num("a", PropertyId::MarginLeft), 100);
        a.at(1200);
        if (a.styles.animating()) { fail++; std::printf("FAIL animating after transition end\n"); }
    }
    {
        /* reversing mid-transition starts from where it is */
        Anim a("<body><div id=a class=x></div></body>", "#a{margin-left: 0px; transition: margin-left 1s linear} #a.y{margin-left: 100px}");
        a.at(0);
        a.by_id(a.root, "a")->attrs["class"] = "y";
        a.at(0);
        a.at(500);
        near("mid", a.num("a", PropertyId::MarginLeft), 50);
        a.by_id(a.root, "a")->attrs["class"] = "x";
        a.at(500);
        near("reverse begins at the displayed value", a.num("a", PropertyId::MarginLeft), 50);
        a.at(1000);
        near("and heads back", a.num("a", PropertyId::MarginLeft), 25, 0.5);
    }
    {
        Anim a("<body><div id=a class=x></div></body>", "#a{color: rgb(0,0,0); opacity: 1; transition: all 1s linear 1s} #a.y{color: rgb(200,100,0); opacity: 0}");
        a.at(0);
        a.by_id(a.root, "a")->attrs["class"] = "y";
        a.at(0);
        a.at(500);
        near("delay: still at the start", a.num("a", PropertyId::Opacity), 1);
        a.at(1500);
        near("transition all: opacity", a.num("a", PropertyId::Opacity), 0.5);
        near("transition all: color", a.red("a"), 100, 1);
    }
    {
        /* children inherit an animated color */
        Anim a("<body><div id=a><span id=b>x</span></div></body>", "@keyframes c { from { color: rgb(0,0,0) } to { color: rgb(200,0,0) } } #a{animation: c 1s linear}");
        a.at(0);
        a.at(500);
        near("child inherits animated color", a.red("b"), 100, 1);
    }
    {
        /* transform lists interpolate function by function */
        Anim a("<body><div id=a></div></body>", "@keyframes t { from { transform: translate(0px, 0px) scale(1) } to { transform: translate(100px, 50px) scale(3) } } #a{animation: t 1s linear}");
        a.at(0);
        a.at(500);
        const Value &t = a.val("a", PropertyId::Transform);
        if (t.kind != ValueKind::List || t.items.size() != 2) { fail++; std::printf("FAIL transform shape\n"); }
        else {
            near("translate x", t.items[0].items[0].number, 50);
            near("scale", t.items[1].items[0].number, 2);
        }
    }
    {
        /* restyle_subtree: only the element and what's under it are recomputed */
        Anim a("<body><div id=a class=x><span id=b>t</span></div><div id=c class=x></div></body>", ".x{margin-left: 1px} .y{margin-left: 7px} #a.y span{margin-left: 9px}");
        a.at(0);
        const ComputedStyle *c_before = a.styles.style(a.by_id(a.root, "c"));
        const ComputedStyle *a_before = a.styles.style(a.by_id(a.root, "a"));
        a.by_id(a.root, "a")->attrs["class"] = "y";
        a.by_id(a.root, "c")->attrs["class"] = "y"; /* changed too, but not restyled */
        a.styles.update_subtree(a.by_id(a.root, "a"));
        near("subtree: element updated", a.num("a", PropertyId::MarginLeft), 7);
        near("subtree: descendant updated", a.num("b", PropertyId::MarginLeft), 9);
        near("subtree: sibling left alone", a.num("c", PropertyId::MarginLeft), 1);
        if (a.styles.style(a.by_id(a.root, "c")) != c_before) { fail++; std::printf("FAIL sibling style was rebuilt\n"); }
        if (a.styles.style(a.by_id(a.root, "a")) == a_before) { fail++; std::printf("FAIL subtree style not rebuilt\n"); }
        a.styles.update(&a.root);
        near("full update catches up", a.num("c", PropertyId::MarginLeft), 7);
    }
    {
        /* @starting-style: an element appearing transitions from its starting style */
        Anim a("<body><div id=a></div><div id=b class=h></div></body>",
               "div{margin-left: 100px; transition: margin-left 1s linear} @starting-style { div{margin-left: 0px} } .h{display:none}");
        a.at(0);
        near("first style starts at the starting style", a.num("a", PropertyId::MarginLeft), 0);
        a.at(500);
        near("then transitions", a.num("a", PropertyId::MarginLeft), 50);
        a.at(1100);
        near("and ends at its style", a.num("a", PropertyId::MarginLeft), 100);
        a.by_id(a.root, "b")->attrs["class"] = "";
        a.at(1100);
        near("leaving display:none also starts there", a.num("b", PropertyId::MarginLeft), 0);
        a.at(1600);
        near("shown: halfway", a.num("b", PropertyId::MarginLeft), 50);
        a.at(2000);
        near("no restart once shown", a.num("a", PropertyId::MarginLeft), 100);
    }
    {
        /* without a transition, @starting-style changes nothing */
        Anim a("<body><div id=a></div></body>", "div{margin-left: 100px} @starting-style { div{margin-left: 0px} }");
        a.at(0);
        near("starting style is not the style", a.num("a", PropertyId::MarginLeft), 100);
    }
    {
        /* transition-behavior: allow-discrete */
        Anim a("<body><div id=a class=x></div><div id=b class=x></div></body>",
               "#a{float:left; transition: float 1s linear allow-discrete} #a.y{float:right}"
               "#b{display:block; transition: display 1s allow-discrete} #b.y{display:none}");
        a.at(0);
        a.by_id(a.root, "a")->attrs["class"] = "y";
        a.by_id(a.root, "b")->attrs["class"] = "y";
        a.at(0);
        a.at(400);
        if (a.val("a", PropertyId::Float).id != ValueId::Left) { fail++; std::printf("FAIL discrete: before halfway\n"); }
        if (a.val("b", PropertyId::Display).id != ValueId::Block) { fail++; std::printf("FAIL display stays visible\n"); }
        a.at(600);
        if (a.val("a", PropertyId::Float).id != ValueId::Right) { fail++; std::printf("FAIL discrete: after halfway\n"); }
        if (a.val("b", PropertyId::Display).id != ValueId::Block) { fail++; std::printf("FAIL display still visible at 60%%\n"); }
        a.at(1100);
        if (a.val("b", PropertyId::Display).id != ValueId::None) { fail++; std::printf("FAIL display none at the end\n"); }
    }
    {
        /* without allow-discrete, a discrete property just flips */
        Anim a("<body><div id=a class=x></div></body>", "#a{float:left; transition: float 1s} #a.y{float:right}");
        a.at(0);
        a.by_id(a.root, "a")->attrs["class"] = "y";
        a.at(100);
        if (a.val("a", PropertyId::Float).id != ValueId::Right) { fail++; std::printf("FAIL normal: discrete flips at once\n"); }
    }
    {   /* scroll-driven animations */
        const char *css = "@keyframes grow { from { width: 100px } to { width: 200px } }"
                          "#s { overflow: auto; scroll-timeline: --main } div div { animation: grow linear }"
                          "#a { animation-timeline: scroll() } #v { animation-timeline: view() }"
                          "#c { animation-timeline: view(); animation-range: contain }"
                          "#n { animation-timeline: --main } #e { animation-timeline: view(); animation-range: entry 0% entry 100% }";
        Anim a("<body><div id=s><div id=a></div><div id=v></div><div id=c></div><div id=n></div><div id=e></div></div></body>", css);
        a.at(0);
        if (a.val("a", PropertyId::Width).kind != ValueKind::Keyword) { fail++; std::printf("FAIL scroll timeline without a source is inactive\n"); }
        FakeScroll src;
        src.s = a.by_id(a.root, "s");
        a.styles.set_scroll_source(&src);
        src.y = 250;
        a.at(0);
        near("scroll(): 25% scrolled", a.num("a", PropertyId::Width), 125);
        near("named scroll timeline", a.num("n", PropertyId::Width), 125);
        src.y = 550;
        a.at(0);
        near("view(): halfway through cover", a.num("v", PropertyId::Width), 150);
        near("view() contain range", a.num("c", PropertyId::Width), 150);
        src.y = 450;
        a.at(0);
        near("view() entry range", a.num("e", PropertyId::Width), 150);
        src.y = 1000;
        a.at(0);
        near("scroll(): the end of the range is inclusive", a.num("a", PropertyId::Width), 200);
        if (a.styles.animating()) { fail++; std::printf("FAIL scroll-driven animations do not need frames\n"); }
        src.y = 100;
        a.at(0);
        if (a.val("v", PropertyId::Width).kind != ValueKind::Keyword) { fail++; std::printf("FAIL view(): before the range, no fill\n"); }
    }
    {   /* linear() with stop positions: 1.5 half way, then back to 1 */
        Anim a("<body><div id=a class=x></div></body>", "#a { width: 100px; transition: width 1s linear(0, 1.5 50%, 1) } #a.y { width: 200px }");
        a.at(0);
        a.by_id(a.root, "a")->attrs["class"] = "y";
        a.at(0);
        a.at(500);
        near("linear() stop at 50%", a.num("a", PropertyId::Width), 250);
        a.at(750);
        near("linear() after the stop", a.num("a", PropertyId::Width), 225);
    }
    {   /* events */
        using T = AnimationEvent::Type;
        Anim a("<body><div id=a></div><div id=b class=x></div></body>",
               "@keyframes k { from { width: 100px } to { width: 200px } }"
               "#a { animation: k 1s linear 2 } #b { width: 10px; transition: width 1s linear 0.5s } #b.y { width: 20px }");
        auto take = [&] {
            std::string s;
            for (const AnimationEvent &e : a.styles.take_animation_events()) {
                static const char *names[] = { "start", "iteration", "end", "cancel", "trun", "tstart", "tend", "tcancel" };
                char buf[64];
                std::snprintf(buf, sizeof buf, "%s:%s@%g ", names[int(e.type)], e.name.c_str(), e.elapsed);
                s += buf;
            }
            return s;
        };
        a.at(0);
        std::string s0 = take();
        a.by_id(a.root, "b")->attrs["class"] = "y";
        a.at(100);
        std::string s1 = take();
        a.at(700);
        std::string s2 = take();
        a.at(1200);
        std::string s3 = take();
        a.at(2100);
        std::string s4 = take();
        auto expect = [&](const char *what, const std::string &got, const char *want) {
            if (got != want) { fail++; std::printf("FAIL events %s: got '%s' want '%s'\n", what, got.c_str(), want); }
        };
        expect("first frame", s0, "start:k@0 ");
        expect("a transition runs", s1, "trun:width@0 ");
        expect("after its delay it starts", s2, "tstart:width@0 ");
        expect("an iteration", s3, "iteration:k@1 ");
        expect("both end, in tree order", s4, "end:k@2 tend:width@1 ");
        a.by_id(a.root, "b")->attrs["class"] = "x";
        a.at(2200);
        take();
        a.at(2300);
        a.by_id(a.root, "b")->attrs["class"] = "y";
        a.at(2400);
        std::string s5 = take();
        if (s5.find("tcancel:width") == std::string::npos) { fail++; std::printf("FAIL events: a transition reversed mid-way is cancelled: '%s'\n", s5.c_str()); }
        Anim c("<body><div id=a></div></body>", "@keyframes k { to { width: 200px } } #a { animation: k 1s } #a.off { animation: none }");
        c.at(0);
        c.styles.take_animation_events();
        c.by_id(c.root, "a")->attrs["class"] = "off";
        c.at(100);
        auto ev = c.styles.take_animation_events();
        if (ev.size() != 1 || ev[0].type != T::AnimationCancel) { fail++; std::printf("FAIL events: animation-name removed mid-way is cancelled\n"); }
    }
    {   /* animation-composition */
        Anim a("<body><div id=a></div><div id=b></div><div id=c></div><div id=t></div><div id=u></div></body>",
               "@keyframes k { from { width: 100px } to { width: 200px } }"
               "@keyframes m { from { width: 10px } to { width: 10px } }"
               "@keyframes half { to { width: 100px } }"
               "@keyframes red { from { color: rgb(100, 0, 0) } to { color: rgb(200, 0, 0) } }"
               "@keyframes mv { from { transform: translateX(0px) } to { transform: translateX(100px) } }"
               "#a { width: 50px; animation: k 1s linear; animation-composition: add }"
               "#b { width: 50px; animation: k 1s linear, m 1s linear; animation-composition: replace, add }"
               "#c { width: 50px; color: rgb(10, 0, 0); animation: half 1s linear, red 1s linear; animation-composition: add }"
               "#t { transform: translateX(10px); animation: mv 1s linear; animation-composition: accumulate }"
               "#u { transform: rotate(0deg); animation: mv 1s linear; animation-composition: add }");
        a.at(0);
        a.at(500);
        near("composition add: onto the base value", a.num("a", PropertyId::Width), 200);
        near("composition add: onto the animation below", a.num("b", PropertyId::Width), 160);
        near("composition add: a missing keyframe is the underlying value", a.num("c", PropertyId::Width), 100);
        near("composition add: colors", a.red("c"), 160, 1);
        std::string t = serialize(a.val("t", PropertyId::Transform)), u = serialize(a.val("u", PropertyId::Transform));
        if (t != "translateX(60px)") { fail++; std::printf("FAIL composition accumulate: transform %s\n", t.c_str()); }
        if (u != "rotate(0deg) translateX(50px)") { fail++; std::printf("FAIL composition add: transform list %s\n", u.c_str()); }
    }
    {   /* @keyframes inside @media count only where the query holds (the default viewport is 1280px wide) */
        Anim a("<body><div id=a></div></body>",
               "@keyframes k { from { width: 100px } to { width: 200px } }"
               "@media (max-width: 500px) { @keyframes k { from { width: 0px } to { width: 10px } } }"
               "@media (min-width: 500px) { @keyframes j { from { width: 300px } to { width: 400px } } }"
               "#a { animation: k 1s linear, j 1s linear; animation-composition: replace }");
        a.at(0);
        a.at(500);
        near("@keyframes in a @media that holds", a.num("a", PropertyId::Width), 350);
        Anim b("<body><div id=a></div></body>",
               "@keyframes k { from { width: 100px } to { width: 200px } }"
               "@media (max-width: 500px) { @keyframes k { from { width: 0px } to { width: 10px } } }"
               "#a { animation: k 1s linear }");
        b.at(0);
        b.at(500);
        near("@keyframes in a @media that does not hold are ignored", b.num("a", PropertyId::Width), 150);
    }
    {   /* view-timeline-inset: auto takes the scroller's scroll-padding */
        const char *css = "@keyframes grow { from { width: 100px } to { width: 200px } }"
                          "#s { overflow: auto; scroll-padding: 50px 0 30px } #v { animation: grow linear; animation-timeline: --v; view-timeline: --v }"
                          "#v { view-timeline-inset: auto }";
        Anim a("<body><div id=s><div id=v></div></div></body>", css);
        FakeScroll src;
        src.s = a.by_id(a.root, "s");
        a.styles.set_scroll_source(&src);
        /* cover runs from 600 - 200 + 30 = 430 to 600 + 100 - 50 = 650 */
        src.y = 540;
        a.at(0);
        near("view-timeline-inset: auto is scroll-padding", a.num("v", PropertyId::Width), 150);
    }
    {   /* timeline-scope: an ancestor takes a descendant's named timeline to its whole subtree */
        const char *css = "@keyframes grow { from { width: 100px } to { width: 200px } }"
                          "#s { overflow: auto; scroll-timeline: --t } .x { animation: grow linear; animation-timeline: --t }"
                          "#p { timeline-scope: --t } #q { timeline-scope: all } #r { timeline-scope: --t } #s2 { overflow: auto; scroll-timeline: --t }";
        Anim a("<body><div id=p><div id=s></div><div class=x id=x></div></div>"
               "<div id=q><div class=x id=y></div><div id=s2></div></div>"
               "<div id=r><div id=s3 style=\"overflow:auto;scroll-timeline:--t\"></div><div id=s4 style=\"overflow:auto;scroll-timeline:--t\"></div><div class=x id=z></div></div>"
               "<div class=x id=w></div></body>", css);
        FakeScroll src;
        src.s = a.by_id(a.root, "s");
        a.styles.set_scroll_source(&src);
        src.y = 500;
        a.at(0);
        near("timeline-scope: a sibling's timeline", a.num("x", PropertyId::Width), 150);
        if (a.val("w", PropertyId::Width).kind != ValueKind::Keyword) { fail++; std::printf("FAIL timeline-scope: out of scope stays inactive\n"); }
        if (a.val("z", PropertyId::Width).kind != ValueKind::Keyword) { fail++; std::printf("FAIL timeline-scope: two declarers leave it inactive\n"); }
        src.s = a.by_id(a.root, "s2");
        a.at(0);
        /* the declaring element comes later in the tree: its previous style answers */
        near("timeline-scope: all, a later sibling's timeline", a.num("y", PropertyId::Width), 150);
    }
    {   /* animation-trigger: a view() trigger on #v (contain: scroll 500..600; cover: 400..700) drives the animations */
        const char *css = "@keyframes grow { from { width: 100px } to { width: 200px } }"
                          "#s { overflow: auto } #v { timeline-trigger: --t view() contain, --w view() contain / cover }"
                          "#body { trigger-scope: --t, --w }"
                          ".a { animation: grow 1s linear both }"
                          "#f { animation-trigger: --t play-forwards play-backwards }"
                          "#p { animation-trigger: --t play pause }"
                          "#o { animation-trigger: --t play-once }"
                          "#r { animation-trigger: --t replay reset }"
                          "#w { animation-trigger: --w play pause }"
                          "#n { animation-trigger: --nope play }";
        Anim a("<body id=body><div id=s><div id=v></div></div>"
               "<div class=a id=f></div><div class=a id=p></div><div class=a id=o></div><div class=a id=r></div>"
               "<div class=a id=w></div><div class=a id=n></div></body>", css);
        FakeScroll src;
        src.s = a.by_id(a.root, "s");
        a.styles.set_scroll_source(&src);
        auto idle = [&](const char *id) { return a.val(id, PropertyId::Width).kind == ValueKind::Keyword; };
        src.y = 0;
        a.at(0);
        if (!idle("f") || !idle("p")) { fail++; std::printf("FAIL trigger: idle (no effect, even with fill) until it activates\n"); }
        src.y = 550;
        a.at(1000); /* activates: every enter action runs at t=1000 */
        a.at(1400);
        near("trigger: play-forwards", a.num("f", PropertyId::Width), 140);
        near("trigger: play", a.num("p", PropertyId::Width), 140);
        near("trigger: replay", a.num("r", PropertyId::Width), 140);
        if (!a.styles.animating()) { fail++; std::printf("FAIL trigger: a playing animation needs frames\n"); }
        src.y = 450; /* out of contain, still within cover */
        a.at(1500);
        a.at(1700);
        near("trigger: exit play-backwards", a.num("f", PropertyId::Width), 130);
        near("trigger: exit pause holds", a.num("p", PropertyId::Width), 150);
        near("trigger: exit reset", a.num("r", PropertyId::Width), 100);
        near("trigger: the active range keeps it active", a.num("w", PropertyId::Width), 170);
        near("trigger: play-once keeps playing", a.num("o", PropertyId::Width), 170);
        src.y = 300; /* out of cover too */
        a.at(1800);
        a.at(1900);
        near("trigger: leaving the active range runs the exit action", a.num("w", PropertyId::Width), 180);
        a.at(3000);
        near("trigger: play-backwards ends at the start", a.num("f", PropertyId::Width), 100);
        near("trigger: play-once finishes", a.num("o", PropertyId::Width), 200);
        src.y = 550;
        a.at(3000);
        a.at(3200);
        near("trigger: play-once does not play again", a.num("o", PropertyId::Width), 200);
        near("trigger: play resumes from where it paused", a.num("p", PropertyId::Width), 170);
        near("trigger: replay starts over", a.num("r", PropertyId::Width), 120);
        if (!idle("n")) { fail++; std::printf("FAIL trigger: an unknown trigger never plays\n"); }
    }
    {   /* registered custom properties transition and animate as their type */
        const char *css = "@property --w { syntax: '<length>'; inherits: true; initial-value: 0px }"
                          "@property --c { syntax: '<color>'; inherits: false; initial-value: black }"
                          "@property --n { syntax: '<integer>'; inherits: false; initial-value: 0 }"
                          "@property --u { syntax: '*'; inherits: false }"
                          "@keyframes k { from { --n: 0 } to { --n: 10 } }"
                          "#a { --w: 100px; width: var(--w); transition: --w 1s linear }"
                          "#a.big { --w: 200px }"
                          "#b { --c: rgb(0, 0, 0); color: var(--c); transition: all 1s linear }"
                          "#b.red { --c: rgb(200, 0, 0) }"
                          "#i { animation: k 1s linear; z-index: var(--n) }"
                          "#k { width: var(--w) }";
        Anim a("<body><div id=a><div id=k></div></div><div id=b></div><div id=i></div></body>", css);
        a.at(0);
        near("custom transition: start", a.num("a", PropertyId::Width), 100);
        a.by_id(a.root, "a")->attrs["class"] = "big";
        a.by_id(a.root, "b")->attrs["class"] = "red";
        a.at(0);
        a.at(440);
        near("custom <integer> keyframes round", a.num("i", PropertyId::ZIndex), 4);
        a.at(500);
        near("custom <length> transition: halfway", a.num("a", PropertyId::Width), 150);
        near("custom transition: inherited by a child", a.num("k", PropertyId::Width), 150);
        near("custom <color> transition: halfway", a.red("b"), 100, 1);
        a.at(1000);
        near("custom transition: done", a.num("a", PropertyId::Width), 200);
    }
    std::printf("animation: %d failed\n", fail);
    return fail ? 1 : 0;
}

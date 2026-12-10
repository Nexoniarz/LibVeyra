/* See animation.h */
#include "animation.h"
#include "timeline.h"

#include "../paint/color.h"
#include "../parser/tokenizer.h"
#include "../values/consume.h"
#include "../values/longhands.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdio>

namespace veyra::css {

namespace {

using P = PropertyId;
using V = ValueId;

std::string ident_of(const Value &v)
{
    if (v.kind == ValueKind::Keyword) return std::string(value_name(v.id));
    return v.text;
}

/* the i-th item of a list-valued longhand (lists repeat to fit) */
const Value &nth(const Value &v, size_t i)
{
    if ((v.kind == ValueKind::CommaList || v.kind == ValueKind::List) && !v.items.empty())
        return v.items[i % v.items.size()];
    return v;
}
size_t count_of(const Value &v)
{
    return (v.kind == ValueKind::CommaList || v.kind == ValueKind::List) && !v.items.empty() ? v.items.size() : 1;
}

double seconds(const Value &v)
{
    if (v.kind != ValueKind::Numeric) return 0;
    return v.unit == Unit::Ms ? v.number / 1000 : v.number;
}

double bezier(double x1, double y1, double x2, double y2, double x)
{
    if (x <= 0) return 0;
    if (x >= 1) return 1;
    auto at = [](double a, double b, double t) { return 3 * a * t * (1 - t) * (1 - t) + 3 * b * t * t * (1 - t) + t * t * t; };
    double lo = 0, hi = 1, t = x;
    for (int i = 0; i < 40; i++) {
        t = (lo + hi) / 2;
        double bx = at(x1, x2, t);
        if (std::fabs(bx - x) < 1e-7) break;
        if (bx < x) lo = t; else hi = t;
    }
    return at(y1, y2, t);
}

double steps(int n, const std::string &pos, double x)
{
    if (n < 1) n = 1;
    bool start = pos == "start" || pos == "jump-start", both = pos == "jump-both", none = pos == "jump-none";
    int jumps = none ? n - 1 : both ? n + 1 : n;
    if (jumps < 1) jumps = 1;
    double step = std::floor(x * n);
    if (start || both) step += 1;
    if (x >= 1) step = jumps;
    step = std::min<double>(std::max(step, 0.0), jumps);
    if (none && x >= 1) return 1;
    return step / jumps;
}

bool is_color(const Value &v)
{
    return v.kind == ValueKind::Color || v.kind == ValueKind::ColorMix || v.kind == ValueKind::RelativeColor;
}

bool is_kw(const Value &v, ValueId id) { return v.kind == ValueKind::Keyword && v.id == id; }

/* animation-composition (css-animations-2, web-animations-1 5.4.4): a keyframe value added to, or accumulated
   onto, the underlying value. False when the pair does not combine (the keyframe value then replaces). */
bool compose(const Value &under, const Value &v, bool accumulate, const Rgba &cur, Value &out)
{
    if (under.kind == ValueKind::Numeric && v.kind == ValueKind::Numeric && under.unit == v.unit) {
        out = v;
        out.number = under.number + v.number;
        return true;
    }
    Rgba a, b;
    if (v.kind != ValueKind::List && to_rgba(under, cur, a) && to_rgba(v, cur, b)) {
        auto sum = [](uint8_t x, uint8_t y) { return uint32_t(std::min(255, int(x) + int(y))); };
        out = Value::color(sum(a.r, b.r) << 24 | sum(a.g, b.g) << 16 | sum(a.b, b.b) << 8 | sum(a.a, b.a));
        return true;
    }
    /* transform lists: add appends the keyframe's functions; accumulate sums the arguments of matching ones */
    auto functions = [](const Value &x, std::vector<Value> &fs) {
        if (x.kind == ValueKind::Function) { fs.push_back(x); return true; }
        if (x.kind == ValueKind::List && !x.items.empty()) {
            for (const Value &i : x.items)
                if (i.kind != ValueKind::Function) return false;
            fs = x.items;
            return true;
        }
        return false;
    };
    std::vector<Value> fu, fv;
    if (!functions(v, fv)) return false;
    if (is_kw(under, ValueId::None)) { out = v; return true; }
    if (!functions(under, fu)) return false;
    bool matching = accumulate && fu.size() == fv.size();
    for (size_t i = 0; matching && i < fu.size(); i++) {
        if (fu[i].id != fv[i].id || fu[i].text != fv[i].text || fu[i].items.size() != fv[i].items.size()) { matching = false; break; }
        for (size_t k = 0; k < fu[i].items.size(); k++) {
            const Value &x = fu[i].items[k], &y = fv[i].items[k];
            if (x.kind != ValueKind::Numeric || y.kind != ValueKind::Numeric || x.unit != y.unit) { matching = false; break; }
        }
    }
    if (matching) {
        for (size_t i = 0; i < fu.size(); i++) {
            std::string_view name = fu[i].kind == ValueKind::Function && fu[i].text.empty() ? value_name(fu[i].id) : std::string_view(fu[i].text);
            bool scale = name.substr(0, 5) == "scale";
            for (size_t k = 0; k < fu[i].items.size(); k++)
                fu[i].items[k].number += fv[i].items[k].number - (scale ? 1 : 0); /* scales accumulate from 1 */
        }
    } else {
        fu.insert(fu.end(), fv.begin(), fv.end());
    }
    out = Value::list(ValueKind::List, std::move(fu));
    return true;
}

} // namespace

double ease(const Value &t, double x)
{
    x = std::min(1.0, std::max(0.0, x));
    if (t.kind == ValueKind::Keyword || t.kind == ValueKind::CustomIdent) {
        std::string n = ident_of(t);
        if (n == "linear") return x;
        if (n == "ease") return bezier(0.25, 0.1, 0.25, 1, x);
        if (n == "ease-in") return bezier(0.42, 0, 1, 1, x);
        if (n == "ease-out") return bezier(0, 0, 0.58, 1, x);
        if (n == "ease-in-out") return bezier(0.42, 0, 0.58, 1, x);
        if (n == "step-start") return x > 0 ? 1 : 0;
        if (n == "step-end") return x >= 1 ? 1 : 0;
        return x;
    }
    if (t.kind == ValueKind::Function) {
        std::string fn = t.text.empty() ? std::string(value_name(t.id)) : t.text;
        if (fn == "cubic-bezier" && t.items.size() == 4)
            return bezier(t.items[0].number, t.items[1].number, t.items[2].number, t.items[3].number, x);
        if (fn == "steps" && !t.items.empty())
            return steps(static_cast<int>(t.items[0].number), t.items.size() > 1 ? ident_of(t.items[1]) : "end", x);
        if (fn == "linear") {
            /* linear(): the points, their inputs filled in (css-easing-2 2.1.1), then the line between them */
            std::vector<double> out, at; /* at: NaN where not given */
            const double nan = std::numeric_limits<double>::quiet_NaN();
            for (const Value &i : t.items) {
                if (i.kind == ValueKind::Numeric) { out.push_back(i.number); at.push_back(nan); }
                else if (i.kind == ValueKind::List && i.items.size() >= 2) {
                    for (size_t k = 1; k < i.items.size(); k++) { out.push_back(i.items[0].number); at.push_back(i.items[k].number / 100); }
                }
            }
            size_t n = out.size();
            if (n < 2) return x;
            if (std::isnan(at[0])) at[0] = 0;
            if (std::isnan(at[n - 1])) at[n - 1] = 1;
            double most = at[0];
            for (size_t k = 1; k < n; k++)
                if (!std::isnan(at[k])) { at[k] = std::max(at[k], most); most = at[k]; }
            for (size_t k = 1; k < n;) { /* a run without inputs: spread evenly between its neighbours */
                if (!std::isnan(at[k])) { k++; continue; }
                size_t e = k;
                while (std::isnan(at[e])) e++;
                for (size_t j = k; j < e; j++) at[j] = at[k - 1] + (at[e] - at[k - 1]) * double(j - k + 1) / double(e - k + 1);
                k = e;
            }
            /* the segment x falls in: the last point at or before it (the first two before the start, the last two
               after the end) */
            size_t a = 0;
            for (size_t k = 0; k + 1 < n; k++) if (at[k] <= x) a = k;
            if (x > at[n - 1]) a = n - 2;
            size_t b = a + 1;
            while (b + 1 < n && at[b] == at[a]) { a = b; b++; }
            if (at[b] == at[a]) return out[b];
            return out[a] + (out[b] - out[a]) * (x - at[a]) / (at[b] - at[a]);
        }    }
    return x;
}

bool interpolate(const Value &a, const Value &b, double t, const Rgba &cur, Value &out)
{
    if (a == b) { out = a; return true; }
    if (a.kind == ValueKind::Numeric && b.kind == ValueKind::Numeric && a.unit == b.unit) {
        out = a;
        out.number = a.number + (b.number - a.number) * t;
        return true;
    }
    if (is_color(a) && is_color(b)) {
        Rgba x, y;
        if (!to_rgba(a, cur, x) || !to_rgba(b, cur, y)) return false;
        double ax = x.a / 255.0, ay = y.a / 255.0, ar = ax + (ay - ax) * t;
        auto ch = [&](uint8_t p, uint8_t q) {
            if (ar <= 0) return 0.0;
            double pm = p * ax, qm = q * ay;
            return (pm + (qm - pm) * t) / ar;
        };
        auto cl = [](double v) { return static_cast<uint32_t>(std::lround(std::min(255.0, std::max(0.0, v)))); };
        uint32_t rgba = (cl(ch(x.r, y.r)) << 24) | (cl(ch(x.g, y.g)) << 16) | (cl(ch(x.b, y.b)) << 8) | cl(ar * 255);
        out = Value::color(rgba);
        return true;
    }
    if (a.kind == b.kind && a.id == b.id && a.text == b.text && a.items.size() == b.items.size() && !a.items.empty() &&
        (a.kind == ValueKind::List || a.kind == ValueKind::CommaList || a.kind == ValueKind::Pair ||
         a.kind == ValueKind::SlashList || a.kind == ValueKind::Function)) {
        Value r = a;
        for (size_t i = 0; i < a.items.size(); i++)
            if (!interpolate(a.items[i], b.items[i], t, cur, r.items[i])) return false;
        out = std::move(r);
        return true;
    }
    return false;
}

void Animator::collect(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, const RuleConditions &c)
{
    for (const auto &rp : rules) {
        const Rule &r = *rp;
        if (r.type == RuleType::Keyframes) {
            KeyframeSet set;
            for (const auto &kp : r.children) {
                if (kp->type != RuleType::Keyframe) continue;
                for (const KeyframeOffset &k : kp->keys) {
                    if (!k.range_name.empty()) continue;
                    Frame f;
                    f.offset = k.offset;
                    f.block = make_block(sheet, kp->declarations);
                    for (const Longhand &l : f.block->normal)
                        if (l.id == P::AnimationTimingFunction) { f.easing = nth(l.value, 0); f.has_easing = true; }
                    set.frames.push_back(std::move(f));
                }
            }
            std::stable_sort(set.frames.begin(), set.frames.end(), [](const Frame &a, const Frame &b) { return a.offset < b.offset; });
            sets_[std::string(r.name)] = std::move(set); /* the last of a name wins */
        } else if (r.type == RuleType::LayerBlock) {
            collect(sheet, r.children, c);
        } else if (r.type == RuleType::Media || r.type == RuleType::Supports) {
            if (!c.applies || c.applies(sheet, r)) collect(sheet, r.children, c); /* only where the condition holds */
        }
    }
}

void Animator::set_sheets(const std::vector<SheetInput> &sheets, const RuleConditions &conditions)
{
    sets_.clear();
    for (const SheetInput &s : sheets)
        if (s.sheet) collect(*s.sheet, s.sheet->rules, conditions);
}

void Animator::begin_update(std::unordered_map<ElementHandle, std::shared_ptr<const ComputedStyle>> previous)
{
    previous_ = std::move(previous);
    epoch_++;
    active_next_ = false;
}

bool Animator::appearing(ElementHandle e) const
{
    auto it = previous_.find(e);
    if (it == previous_.end() || !it->second) return true;
    const Value &d = it->second->get(P::Display);
    return d.kind == ValueKind::Keyword && d.id == ValueId::None;
}

void Animator::cancel_all(ElementHandle e, const ElementState &st)
{
    for (const AnimState &a : st.animations)
        if (a.phase == 0 || a.phase == 1) event(AnimationEvent::Type::AnimationCancel, e, a.name, 0);
    for (const auto &[id, tr] : st.transitions)
        event(AnimationEvent::Type::TransitionCancel, e, std::string(property_name(id)), std::max(0.0, now_ - tr.start - tr.delay));
    for (const auto &[name, tr] : st.custom_transitions)
        event(AnimationEvent::Type::TransitionCancel, e, name, std::max(0.0, now_ - tr.start - tr.delay));
}

void Animator::end_update(bool partial)
{
    if (!partial)
        for (auto it = state_.begin(); it != state_.end();) {
            if (it->second.epoch != epoch_) { cancel_all(it->first, it->second); running_.erase(it->first); it = state_.erase(it); } /* gone or display: none */
            else ++it;
        }
    previous_.clear();
    (void)partial; /* animating() asks running_, kept per element */
}

namespace {

/* a registered custom property's computed text as a typed value, for its syntax's one type (the
   interpolable ones); false otherwise */
bool custom_typed(std::string_view type, const std::string &text, Value &out)
{
    Tokenizer tz(text);
    auto toks = tz.all();
    Stream s(toks.data(), toks.size());
    s.consume_ws();
    Context ctx;
    Maybe v;
    if (type == "length") v = consume_length(s, ctx, ValueRange::All);
    else if (type == "length-percentage") v = consume_length_or_percent(s, ctx, ValueRange::All);
    else if (type == "percentage") v = consume_percent(s, ctx, ValueRange::All);
    else if (type == "number" || type == "integer") v = consume_number(s, ctx, ValueRange::All);
    else if (type == "angle") v = consume_angle(s, ctx);
    else if (type == "color") { LocalContext local; v = parse_longhand(P::Color, s, ctx, local); }
    else return false;
    s.consume_ws();
    if (!v || !s.at_end()) return false;
    out = std::move(*v);
    return true;
}

} // namespace

const std::vector<Longhand> &Animator::overrides(ElementHandle e, const ComputedStyle &base,
                                                 const std::shared_ptr<const ComputedStyle> &parent,
                                                 const ComputeContext &context, const WritingContext &writing)
{
    out_.clear();
    custom_out_.clear();
    running_.erase(e); /* set again below if something still moves */
    const Value &names = base.get(P::AnimationName);
    const Value &durs = base.get(P::TransitionDuration), &tdelays = base.get(P::TransitionDelay);
    bool want_anim = false;
    if (!sets_.empty())
        for (size_t i = 0; i < count_of(names) && !want_anim; i++) {
            std::string n = ident_of(nth(names, i));
            want_anim = !n.empty() && n != "none";
        }
    bool want_trans = false;
    for (size_t i = 0; i < count_of(durs) && !want_trans; i++)
        want_trans = seconds(nth(durs, i)) > 0 || seconds(nth(tdelays, i)) > 0;
    auto prev_it = previous_.find(e);
    auto st_it = state_.find(e);
    auto set_custom = [&](const std::string &name, std::string_view type, const Value &v) {
        Value shown = v;
        if (type == "integer" && shown.kind == ValueKind::Numeric) shown.number = std::round(shown.number);
        std::string text = serialize(shown);
        for (auto &c : custom_out_)
            if (c.first == name) { c.second = std::move(text); return; }
        custom_out_.emplace_back(name, std::move(text));
    };
    if (!want_anim && !want_trans && st_it == state_.end())
        return out_;
    if (!want_anim && !want_trans) {
        cancel_all(e, st_it->second);
        state_.erase(st_it);
        return out_;
    }
    ElementState &st = state_[e];
    st.epoch = epoch_;
    Rgba cur { 0, 0, 0, 255 };
    to_rgba(base.get(P::Color), cur, cur);

    auto set_out = [&](PropertyId id, Value v) {
        for (Longhand &l : out_)
            if (l.id == id) { l.value = std::move(v); return; }
        Longhand l;
        l.id = id;
        l.value = std::move(v);
        out_.push_back(std::move(l));
    };

    /* ---- transitions ---- */
    if (want_trans || !st.transitions.empty()) {
        const Value &props = base.get(P::TransitionProperty), &timing = base.get(P::TransitionTimingFunction);
        const Value &behaviors = base.get(P::TransitionBehavior);
        auto covers = [&](PropertyId id, size_t &index) -> bool {
            bool found = false;
            for (size_t i = 0; i < count_of(props); i++) {
                const Value &p = nth(props, i);
                std::string n = ident_of(p);
                if (n == "none") continue;
                if (n == "all") { index = i; found = true; continue; }
                PropertyId pid = property_by_name(n);
                if (pid == PropertyId::Invalid) continue;
                if (pid == id) { index = i; found = true; continue; }
                if (property_is_shorthand(pid)) {
                    const PropertyInfo &info = property_info(pid);
                    for (size_t k = 0; k < info.n_longhands; k++)
                        if (info.longhands[k] == id) { index = i; found = true; }
                }
            }
            return found;
        };
        if (prev_it != previous_.end() && want_trans) {
            const ComputedStyle &before = *prev_it->second;
            for (unsigned pi = 0; pi < kPropertyCount; pi++) {
                PropertyId id = static_cast<PropertyId>(pi);
                if (property_is_shorthand(id) || id == P::TransitionProperty) continue;
                const Value &nv = base.get(id), &ov = before.get(id);
                if (&nv == &ov) continue;
                size_t idx = 0;
                if (!covers(id, idx)) continue;
                double dur = seconds(nth(durs, idx)) * 1000, delay = seconds(nth(tdelays, idx)) * 1000;
                if (dur <= 0 && delay <= 0) continue;
                auto run = st.transitions.find(id);
                if (run != st.transitions.end()) {
                    if (run->second.to == nv) continue; /* still heading there */
                } else if (nv == ov) {
                    continue;
                }
                Value from = run != st.transitions.end() ? run->second.shown : ov;
                if (from == nv) { /* back where it started: the running one is cancelled */
                    event(AnimationEvent::Type::TransitionCancel, e, std::string(property_name(id)), std::max(0.0, now_ - run->second.start - run->second.delay));
                    st.transitions.erase(id);
                    continue;
                }
                Value probe;
                bool discrete = false;
                if (!interpolate(from, nv, 0.5, cur, probe)) {
                    const Value &bh = nth(behaviors, idx);
                    discrete = bh.kind == ValueKind::Keyword && bh.id == ValueId::AllowDiscrete;
                    if (!discrete) {
                        if (run != st.transitions.end()) {
                            event(AnimationEvent::Type::TransitionCancel, e, std::string(property_name(id)), std::max(0.0, now_ - run->second.start - run->second.delay));
                            st.transitions.erase(run);
                        }
                        continue;
                    }
                }
                Transition tr;
                tr.discrete = discrete;
                tr.from = from; tr.to = nv; tr.shown = from;
                tr.start = now_; tr.duration = dur; tr.delay = delay;
                tr.easing = nth(timing, idx);
                if (run != st.transitions.end())
                    event(AnimationEvent::Type::TransitionCancel, e, std::string(property_name(id)), std::max(0.0, now_ - run->second.start - run->second.delay));
                event(AnimationEvent::Type::TransitionRun, e, std::string(property_name(id)), 0);
                st.transitions[id] = std::move(tr);
            }
        }
        for (auto it = st.transitions.begin(); it != st.transitions.end();) {
            Transition &tr = it->second;
            const Value &nv = base.get(it->first);
            std::string pname(property_name(it->first));
            double t = now_ - tr.start - tr.delay;
            if (!(tr.to == nv)) { /* retargeted back or removed */
                event(AnimationEvent::Type::TransitionCancel, e, pname, std::max(0.0, t));
                it = st.transitions.erase(it);
                continue;
            }
            if (t >= 0 && !tr.started) { tr.started = true; event(AnimationEvent::Type::TransitionStart, e, pname, 0); }
            if (t >= tr.duration) {
                event(AnimationEvent::Type::TransitionEnd, e, pname, tr.duration);
                it = st.transitions.erase(it);
                continue;
            }
            running_.insert(e);
            if (tr.discrete) {
                /* display and content-visibility keep the visible value for the whole transition
                   (css-transitions-2 / css-display-4); anything else flips halfway */
                auto none = [](const Value &v) { return v.kind == ValueKind::Keyword && (v.id == ValueId::None || v.id == ValueId::Hidden); };
                bool visibility_like = it->first == P::Display || it->first == P::ContentVisibility;
                double p = t < 0 ? 0 : tr.duration > 0 ? ease(tr.easing, t / tr.duration) : 1;
                const Value *v;
                if (visibility_like && none(tr.to)) v = &tr.from;
                else if (visibility_like && none(tr.from)) v = &tr.to;
                else v = p < 0.5 ? &tr.from : &tr.to;
                tr.shown = *v;
                set_out(it->first, *v);
            } else if (t >= 0) {
                double p = tr.duration > 0 ? ease(tr.easing, t / tr.duration) : 1;
                Value v;
                if (interpolate(tr.from, tr.to, p, cur, v)) { tr.shown = v; set_out(it->first, std::move(v)); }
            } else {
                set_out(it->first, tr.from);
            }
            ++it;
        }
    }

    /* ---- transitions of registered custom properties ---- */
    if (context.registry && (want_trans || !st.custom_transitions.empty())) {
        const Value &props = base.get(P::TransitionProperty), &timing = base.get(P::TransitionTimingFunction);
        const auto &now_c = base.custom();
        auto covers_custom = [&](const std::string &name, size_t &index) {
            bool found = false;
            for (size_t i = 0; i < count_of(props); i++) {
                std::string n = ident_of(nth(props, i));
                if (n == "all" || n == name) { index = i; found = true; }
            }
            return found;
        };
        if (prev_it != previous_.end() && want_trans) {
            const auto &old_c = prev_it->second->custom();
            for (const auto &[name, reg] : *context.registry) {
                std::string_view type = syntax_single_type(reg.syntax);
                size_t idx = 0;
                if (!covers_custom(name, idx)) continue;
                auto nit = now_c.find(name), oit = old_c.find(name);
                if (nit == now_c.end() || oit == old_c.end()) continue;
                double dur = seconds(nth(durs, idx)) * 1000, delay = seconds(nth(tdelays, idx)) * 1000;
                if (dur <= 0 && delay <= 0) continue;
                Value nv, ov;
                if (!custom_typed(type, nit->second, nv)) continue;
                auto run = st.custom_transitions.find(name);
                if (run != st.custom_transitions.end()) {
                    if (run->second.to == nv) continue;
                } else if (nit->second == oit->second) {
                    continue;
                }
                Value from;
                if (run != st.custom_transitions.end()) from = run->second.shown;
                else if (!custom_typed(type, oit->second, from)) continue;
                if (from == nv) {
                    event(AnimationEvent::Type::TransitionCancel, e, name, std::max(0.0, now_ - run->second.start - run->second.delay));
                    st.custom_transitions.erase(name);
                    continue;
                }
                Value probe;
                if (!interpolate(from, nv, 0.5, cur, probe)) continue;
                Transition tr;
                tr.from = from; tr.to = nv; tr.shown = from;
                tr.start = now_; tr.duration = dur; tr.delay = delay;
                tr.easing = nth(timing, idx);
                if (run != st.custom_transitions.end())
                    event(AnimationEvent::Type::TransitionCancel, e, name, std::max(0.0, now_ - run->second.start - run->second.delay));
                event(AnimationEvent::Type::TransitionRun, e, name, 0);
                st.custom_transitions[name] = std::move(tr);
            }
        }
        for (auto it = st.custom_transitions.begin(); it != st.custom_transitions.end();) {
            Transition &tr = it->second;
            auto reg = context.registry->find(it->first);
            auto nit = now_c.find(it->first);
            Value nv;
            std::string_view type = reg == context.registry->end() ? std::string_view() : syntax_single_type(reg->second.syntax);
            double t = now_ - tr.start - tr.delay;
            if (nit == now_c.end() || !custom_typed(type, nit->second, nv) || !(nv == tr.to)) {
                event(AnimationEvent::Type::TransitionCancel, e, it->first, std::max(0.0, t));
                it = st.custom_transitions.erase(it);
                continue;
            }
            if (t >= 0 && !tr.started) { tr.started = true; event(AnimationEvent::Type::TransitionStart, e, it->first, 0); }
            if (t >= tr.duration) {
                event(AnimationEvent::Type::TransitionEnd, e, it->first, tr.duration);
                it = st.custom_transitions.erase(it);
                continue;
            }
            running_.insert(e);
            Value v = tr.from;
            if (t >= 0) {
                double p = tr.duration > 0 ? ease(tr.easing, t / tr.duration) : 1;
                if (!interpolate(tr.from, tr.to, p, cur, v)) v = tr.to;
            }
            tr.shown = v;
            set_custom(it->first, type, v);
            ++it;
        }
    }

    /* ---- animations ---- */
    std::vector<AnimState> next;
    if (want_anim) {
        const Value &dur = base.get(P::AnimationDuration), &delay = base.get(P::AnimationDelay),
                    &iters = base.get(P::AnimationIterationCount), &dir = base.get(P::AnimationDirection),
                    &fill = base.get(P::AnimationFillMode), &play = base.get(P::AnimationPlayState),
                    &tf = base.get(P::AnimationTimingFunction), &timelines = base.get(P::AnimationTimeline),
                    &range_starts = base.get(P::AnimationRangeStart), &range_ends = base.get(P::AnimationRangeEnd),
                    &triggers = base.get(P::AnimationTrigger), &compositions = base.get(P::AnimationComposition);
        std::map<PropertyId, Value> stacked; /* what the animations so far set: the next one's underlying value */
        size_t n = count_of(names);
        for (size_t i = 0; i < n; i++) {
            std::string name = ident_of(nth(names, i));
            if (name.empty() || name == "none") continue;
            auto ks = sets_.find(name);
            AnimState as;
            as.name = name;
            as.start = now_;
            for (const AnimState &old : st.animations)
                if (old.name == name) { as = old; break; }
            bool paused = ident_of(nth(play, i)) == "paused";
            if (paused && as.paused_at < 0) as.paused_at = now_;
            if (!paused && as.paused_at >= 0) { as.start += now_ - as.paused_at; as.paused_at = -1; }
            next.push_back(as);
            if (ks == sets_.end() || ks->second.frames.empty()) continue;

            double d = seconds(nth(dur, i)) * 1000, dl = seconds(nth(delay, i)) * 1000;
            const Value &icv = nth(iters, i);
            double count = icv.kind == ValueKind::Numeric ? std::max(0.0, icv.number) : (ident_of(icv) == "infinite" ? INFINITY : 1.0);
            std::string dirn = ident_of(nth(dir, i)), fillm = ident_of(nth(fill, i));
            bool fwd = fillm == "forwards" || fillm == "both", back = fillm == "backwards" || fillm == "both";
            double eff_now = as.paused_at >= 0 ? as.paused_at : now_;
            double t = eff_now - as.start - dl;
            /* a scroll-driven animation: its time is the timeline's progress, a timeline 100 units long
               into which the delay and the iterations scale (an auto duration fills it) */
            const Value &tlv = nth(timelines, i);
            const Value &trig = nth(triggers, i);
            bool triggered = trig.kind == ValueKind::List && trig.items.size() >= 2 && trig.items[0].kind == ValueKind::CustomIdent;
            bool scrolled = !triggered && scroll_driven(tlv);
            if (triggered) {
                /* animation-trigger: the trigger's enter action when it activates, its exit action when it
                   deactivates; they play, pause, reset... the animation's own clock */
                AnimState &ns = next.back();
                double total = std::max(0.0, dl) + (count > 0 ? d * count : 0);
                auto current = [&] {
                    double c = ns.playing ? ns.cur + (now_ - ns.since) * ns.rate : ns.cur;
                    return std::clamp(c, 0.0, total);
                };
                auto start = [&](double c) { ns.idle = false; ns.cur = c; ns.since = now_; ns.playing = true; };
                auto act = [&](ValueId a) {
                    double c = ns.idle ? 0 : current();
                    switch (a) {
                    case ValueId::PlayOnce:
                        if (ns.once) break;
                        ns.once = true;
                        [[fallthrough]];
                    case ValueId::Play:
                        /* a finished animation starts over */
                        if (ns.rate > 0 && c >= total) c = 0;
                        else if (ns.rate < 0 && c <= 0 && std::isfinite(total)) c = total;
                        start(c);
                        break;
                    case ValueId::PlayForwards: ns.rate = 1; start(c); break;
                    case ValueId::PlayBackwards: ns.rate = -1; start(c); break;
                    case ValueId::Replay: ns.rate = 1; start(0); break;
                    case ValueId::Pause: if (!ns.idle) { ns.cur = c; ns.playing = false; } break;
                    case ValueId::Reset: ns.idle = false; ns.cur = 0; ns.playing = false; break;
                    default: break;
                    }
                };
                bool on = false;
                if (!trigger_ || !trigger_(e, trig.items[0].text, ns.trig_active, on)) on = false;
                if (on != ns.trig_active) {
                    ns.trig_active = on;
                    const Value *action = on ? &trig.items[1] : trig.items.size() > 2 ? &trig.items[2] : nullptr;
                    if (action && action->kind == ValueKind::Keyword) act(action->id);
                }
                if (ns.idle) continue;
                double c = current();
                if (ns.playing && ((ns.rate > 0 && c >= total) || (ns.rate < 0 && c <= 0))) { ns.cur = c; ns.playing = false; }
                else if (ns.playing) running_.insert(e);
                t = c - dl;
            }
            if (scrolled) {
                double tp;
                if (!timeline_ || !timeline_(e, tlv, nth(range_starts, i), nth(range_ends, i), tp)) continue;
                const double total = 100;
                if (std::isinf(count) || count <= 0) continue;
                if (d <= 0) {
                    dl = 0;
                    d = total / count;
                } else {
                    double scale = total / (std::max(0.0, dl) + d * count);
                    d *= scale;
                    dl *= scale;
                }
                t = tp * total - dl;
                if (std::fabs(t - d * count) < 1e-9) t = d * count - 1e-9; /* the range's end is inclusive */
            }
            double active = d * count;
            double p;
            bool apply = true;
            auto progress = [&](double iter, double frac) {
                bool rev = dirn == "reverse" || (dirn == "alternate" && std::fmod(iter, 2) == 1) ||
                           (dirn == "alternate-reverse" && std::fmod(iter, 2) == 0);
                return rev ? 1 - frac : frac;
            };
            if (t < 0) {
                if (!back) apply = false;
                p = progress(0, 0);
                if (!paused && !scrolled && !triggered) running_.insert(e);
            } else if (t >= active || d <= 0) {
                if (!fwd) apply = false;
                double iter = count > 0 ? std::ceil(count) - 1 : 0, frac = std::fmod(count, 1.0);
                if (count > 0 && frac == 0) frac = 1;
                p = progress(iter, frac);
            } else {
                double iter = std::floor(t / d);
                p = progress(iter, t / d - iter);
                if (!paused && !scrolled && !triggered) running_.insert(e);
            }
            {   /* events: the phase and iteration against what was last seen */
                AnimState &ev = next.back();
                int phase = t < 0 ? 0 : (t >= active || d <= 0) ? 2 : 1;
                double iter = phase == 1 && d > 0 ? std::floor(t / d) : 0;
                double start_elapsed = std::max(0.0, std::min(-dl, active)) + 0.0;
                bool started = ev.phase == 1 || ev.phase == 2;
                if (phase >= 1 && !started) event(AnimationEvent::Type::AnimationStart, e, name, start_elapsed);
                if (phase == 1 && ev.phase == 1 && iter > ev.iteration)
                    event(AnimationEvent::Type::AnimationIteration, e, name, iter * d);
                if (phase == 2 && ev.phase != 2) event(AnimationEvent::Type::AnimationEnd, e, name, active);
                ev.phase = phase;
                ev.iteration = iter;
            }
            if (!apply) continue;

            /* the tracks: property -> (offset, computed value, easing) */
            struct Key { double offset; Value value; const Value *easing; };
            std::map<PropertyId, std::vector<Key>> tracks;
            std::map<std::string, std::vector<Key>> custom_tracks; /* registered custom properties, typed */
            const Value &anim_ease = nth(tf, i);
            for (const Frame &f : ks->second.frames) {
                CascadedStyle fc;
                for (const Longhand &l : f.block->normal) {
                    if (l.id == P::AnimationTimingFunction || property_is_shorthand(l.id)) continue;
                    if (l.value.kind == ValueKind::Unparsed || l.value.kind == ValueKind::Pending) continue;
                    fc.items.emplace_back(logical_to_physical(l.id, writing), &l.value);
                }
                if (context.registry)
                    for (const CustomDecl &cd : f.block->custom_normal)
                        if (context.registry->count(cd.name)) fc.custom[cd.name] = cd.text;
                if (fc.items.empty() && fc.custom.empty()) continue;
                std::shared_ptr<ComputedStyle> fs = compute_style(fc, parent, context, writing);
                for (const auto &it : fc.items)
                    tracks[it.first].push_back({ f.offset, fs->get(it.first), f.has_easing ? &f.easing : &anim_ease });
                for (const auto &[name, text] : fc.custom) {
                    (void)text;
                    auto cv = fs->custom().find(name);
                    Value v;
                    if (cv != fs->custom().end() &&
                        custom_typed(syntax_single_type(context.registry->at(name).syntax), cv->second, v))
                        custom_tracks[name].push_back({ f.offset, std::move(v), f.has_easing ? &f.easing : &anim_ease });
                }
            }
            for (auto &[name, keys] : custom_tracks) {
                std::string_view type = syntax_single_type(context.registry->at(name).syntax);
                auto bc = base.custom().find(name);
                Value bv;
                bool has_base = bc != base.custom().end() && custom_typed(type, bc->second, bv);
                if (keys.front().offset > 0) { if (!has_base) continue; keys.insert(keys.begin(), Key { 0, bv, &anim_ease }); }
                if (keys.back().offset < 1) { if (!has_base) continue; keys.push_back({ 1, bv, &anim_ease }); }
                size_t k = 0;
                while (k + 2 < keys.size() && p >= keys[k + 1].offset) k++;
                const Key &a = keys[k], &b = keys[k + 1];
                double span = b.offset - a.offset;
                double local = std::min(1.0, std::max(0.0, span > 0 ? (p - a.offset) / span : 1));
                double eased = ease(*a.easing, local);
                Value v;
                if (!interpolate(a.value, b.value, eased, cur, v)) v = eased < 0.5 ? a.value : b.value;
                set_custom(name, type, v);
            }
            const Value &comp = nth(compositions, i);
            bool add = is_kw(comp, ValueId::Add), accumulate = is_kw(comp, ValueId::Accumulate);
            for (auto &[id, keys] : tracks) {
                auto under_it = stacked.find(id);
                const Value &under = under_it != stacked.end() ? under_it->second : base.get(id);
                if (add || accumulate)
                    for (Key &key : keys) {
                        Value c;
                        if (compose(under, key.value, accumulate, cur, c)) key.value = std::move(c);
                    }
                /* a missing first or last keyframe is the underlying value itself */
                if (keys.front().offset > 0) keys.insert(keys.begin(), Key { 0, under, &anim_ease });
                if (keys.back().offset < 1) keys.push_back({ 1, under, &anim_ease });
                size_t k = 0;
                while (k + 2 < keys.size() && p >= keys[k + 1].offset) k++;
                const Key &a = keys[k], &b = keys[k + 1];
                double span = b.offset - a.offset;
                double local = span > 0 ? (p - a.offset) / span : 1;
                local = std::min(1.0, std::max(0.0, local));
                double eased = ease(*a.easing, local);
                Value v;
                if (!interpolate(a.value, b.value, eased, cur, v)) v = eased < 0.5 ? a.value : b.value;
                stacked[id] = v;
                set_out(id, std::move(v));
            }
        }
    }
    for (const AnimState &old : st.animations) { /* dropped from animation-name before they ended */
        bool kept = false;
        for (const AnimState &n : next) kept = kept || n.name == old.name;
        if (!kept && (old.phase == 0 || old.phase == 1)) event(AnimationEvent::Type::AnimationCancel, e, old.name, 0);
    }
    st.animations = std::move(next);
    if (st.animations.empty() && st.transitions.empty() && st.custom_transitions.empty()) state_.erase(e);
    return out_;
}

} // namespace veyra::css

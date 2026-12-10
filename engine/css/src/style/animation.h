/* CSS animations (@keyframes + animation-*) and transitions (transition-*): the values an
 * element's properties take at the current time. Ours.
 *
 * The StyleEngine owns an Animator. Each update it asks the animator, element by element,
 * for the properties animations and transitions override; those go back through the cascade
 * so children inherit them. The host sets the time (set_time, ms) and restyles while
 * animating() says something is running.
 *
 * Interpolated: numbers, lengths/percentages of the same unit, colors (sRGB, premultiplied),
 * lists and functions of matching shape (transform functions, shadows, radii pairs). Anything
 * else flips at the halfway point in an animation and doesn't transition. */
#pragma once

#include "../cascade/cascade.h"
#include "../compute/computed.h"
#include "../paint/color.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace veyra::css {

/* the value of an easing (animation-timing-function / transition-timing-function) at x in 0..1 */
double ease(const Value &timing, double x);

/* a blend of a and b at t; false if the two don't interpolate */
bool interpolate(const Value &a, const Value &b, double t, const Rgba &current_color, Value &out);

/* what happened to animations and transitions during a restyle (css-animations-1 4.2, css-transitions-1 6):
   the host dispatches them as DOM events if it has a DOM */
struct AnimationEvent {
    enum class Type : uint8_t {
        AnimationStart, AnimationIteration, AnimationEnd, AnimationCancel,
        TransitionRun, TransitionStart, TransitionEnd, TransitionCancel,
    };
    Type type = Type::AnimationStart;
    ElementHandle element = nullptr;
    std::string name;      /* the animation name, or the transitioning property */
    double elapsed = 0;    /* elapsedTime, in seconds */
};

class Animator {
public:
    /* the @keyframes rules of the sheets; those in @media / @supports count where the conditions hold */
    void set_sheets(const std::vector<SheetInput> &sheets, const RuleConditions &conditions = {});
    void set_time(double ms) { now_ = ms; }
    double time() const { return now_; }
    /* true if something is still running: restyle again at the next frame */
    bool animating() const { return !running_.empty(); }
    bool animating(ElementHandle e) const { return running_.count(e) != 0; }

    /* before a full update: remember the last styles so transitions have a "before" */
    void begin_update(std::unordered_map<ElementHandle, std::shared_ptr<const ComputedStyle>> previous);
    void end_update(bool partial = false); /* partial: only a subtree was restyled, keep the rest's state */
    /* has `e` a before-change style this update? None, or display:none, means it is just appearing */
    bool appearing(ElementHandle e) const;
    /* e's style before the update in progress, if it had one */
    const ComputedStyle *previous_style(ElementHandle e) const
    {
        auto it = previous_.find(e);
        return it == previous_.end() ? nullptr : it->second.get();
    }
    /* @starting-style: the style a just-appearing element transitions from */
    void set_starting(ElementHandle e, std::shared_ptr<const ComputedStyle> style) { previous_[e] = std::move(style); }

    /* the properties animations and transitions set on `e` now, given its style without them.
       Empty when none. The returned values live in the animator until the next call. */
    const std::vector<Longhand> &overrides(ElementHandle e, const ComputedStyle &base,
                                           const std::shared_ptr<const ComputedStyle> &parent,
                                           const ComputeContext &context, const WritingContext &writing);

    bool has_keyframes() const { return !sets_.empty(); }
    /* scroll-driven animations: the progress (0..1 over the attachment range) of an animation on an
       element with a timeline and range, false when the timeline is inactive (timeline.h) */
    /* registered custom properties (@property) that animations and transitions set on the element
       from the last overrides() call: name -> computed value text */
    const std::vector<std::pair<std::string, std::string>> &custom_overrides() const { return custom_out_; }
    using TimelineFn = std::function<bool(ElementHandle, const Value &timeline, const Value &range_start,
                                          const Value &range_end, double &progress)>;
    void set_timeline_resolver(TimelineFn fn) { timeline_ = std::move(fn); }
    /* animation-trigger: is the trigger `name` that e sees active (given its state last seen)? False when no
       such trigger is in scope (timeline.h, trigger_active) */
    using TriggerFn = std::function<bool(ElementHandle, const std::string &name, bool was_active, bool &active)>;
    void set_trigger_resolver(TriggerFn fn) { trigger_ = std::move(fn); }
    /* the events since the last call, in the order they happened; clears them */
    std::vector<AnimationEvent> take_events() { return std::move(events_); }
    /* drops e's animations and transitions (the element is gone) */
    void forget(ElementHandle e) { state_.erase(e); previous_.erase(e); running_.erase(e); }
    /* animations or transitions are running (or were) on e */
    bool has_state(ElementHandle e) const { return state_.count(e) != 0; }

private:
    struct Frame {
        double offset = 0;
        std::unique_ptr<DeclBlock> block;
        Value easing;      /* animation-timing-function set inside the keyframe, Invalid kind if none */
        bool has_easing = false;
    };
    struct KeyframeSet { std::vector<Frame> frames; };
    struct AnimState {
        std::string name;
        double start = 0;
        double paused_at = -1;
        /* an animation with an animation-trigger runs on its own clock, which the trigger's actions drive:
           idle (no effect) until the first one; cur is its time (delay included) as of `since` */
        bool trig_active = false, idle = true, playing = false, once = false;
        double cur = 0, since = 0, rate = 1;
        /* for events: the phase last seen (-1 none yet, 0 before, 1 active, 2 after) and iteration */
        int phase = -1;
        double iteration = 0;
    };
    struct Transition {
        Value from, to;
        double start = 0, duration = 0, delay = 0;
        Value easing;
        Value shown; /* the value last displayed */
        bool discrete = false; /* transition-behavior: allow-discrete on values that don't interpolate */
        bool started = false;  /* transitionstart sent */
    };
    struct ElementState {
        std::vector<AnimState> animations;
        std::map<PropertyId, Transition> transitions;
        std::map<std::string, Transition> custom_transitions; /* registered custom properties */
        uint64_t epoch = 0;
    };

    void collect(const StyleSheet &sheet, const std::vector<std::unique_ptr<Rule>> &rules, const RuleConditions &c);
    TimelineFn timeline_;
    TriggerFn trigger_;

    std::unordered_map<std::string, KeyframeSet> sets_;
    std::unordered_map<ElementHandle, ElementState> state_;
    std::unordered_map<ElementHandle, std::shared_ptr<const ComputedStyle>> previous_;
    void event(AnimationEvent::Type type, ElementHandle e, std::string name, double elapsed_ms)
    {
        events_.push_back({ type, e, std::move(name), elapsed_ms / 1000 });
    }
    void cancel_all(ElementHandle e, const ElementState &st); /* the element's running animations and transitions */
    std::vector<AnimationEvent> events_;
    std::vector<Longhand> out_;
    std::vector<std::pair<std::string, std::string>> custom_out_;
    double now_ = 0;
    uint64_t epoch_ = 0;
    bool active_ = false, active_next_ = false;
    std::unordered_set<ElementHandle> running_; /* elements whose animations or transitions still move */
};

} // namespace veyra::css

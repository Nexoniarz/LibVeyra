"""Properties and keywords the specs (and WPT) have but Blink at our pinned
revision doesn't: the user's call, 2026-10-31, to follow WPT where Chrome 156
lacks a feature. Grammar, initial value and longhands come from W3C webref
(engine/css/src/properties); the parsers are ours, in values/spec_only.cc.

Properties Blink has under a different shape (box-shadow, line-clamp,
text-align and font-synthesis are longhands there, shorthands in the specs)
keep Blink's shape for now: their new longhands are added standalone.

Blink has hanging-punctuation (CSSHangingPunctuation) and max-lines, continue
and block-ellipsis (CSSLineClampAsShorthand) behind flags it doesn't ship even
as experimental; we parse those as the specs say."""

# name -> (inherited, longhands); longhands empty for a longhand
PROPERTIES = {
    # css-text-3/4
    "hanging-punctuation": (True, []),
    "text-align-all": (True, []),
    "text-group-align": (False, []),
    "word-space-transform": (True, []),
    "hyphenate-limit-lines": (True, []),
    # css-overflow-4
    "max-lines": (False, []),
    "continue": (False, []),
    "block-ellipsis": (True, []),
    # css-fonts-4
    "font-synthesis-position": (True, []),
    # css-images-4
    "image-resolution": (True, []),
    # css-grid-3 (grid lanes)
    "fit-tolerance": (False, []),
    # css-borders-4
    "box-shadow-color": (False, []),
    "box-shadow-offset": (False, []),
    "box-shadow-blur": (False, []),
    "box-shadow-spread": (False, []),
    "box-shadow-position": (False, []),
    "border-top-clip": (False, []),
    "border-right-clip": (False, []),
    "border-bottom-clip": (False, []),
    "border-left-clip": (False, []),
    "border-clip": (False, ["border-top-clip", "border-right-clip", "border-bottom-clip", "border-left-clip"]),
    "border-top-radius": (False, ["border-top-left-radius", "border-top-right-radius"]),
    "border-right-radius": (False, ["border-top-right-radius", "border-bottom-right-radius"]),
    "border-bottom-radius": (False, ["border-bottom-left-radius", "border-bottom-right-radius"]),
    "border-left-radius": (False, ["border-top-left-radius", "border-bottom-left-radius"]),
    "border-block-start-radius": (False, ["border-start-start-radius", "border-start-end-radius"]),
    "border-block-end-radius": (False, ["border-end-start-radius", "border-end-end-radius"]),
    "border-inline-start-radius": (False, ["border-start-start-radius", "border-end-start-radius"]),
    "border-inline-end-radius": (False, ["border-start-end-radius", "border-end-end-radius"]),
    # css-text-4: a shorthand of two Blink longhands
    "text-spacing": (True, ["text-spacing-trim", "text-autospace"]),
    # css-text-decor-4, css-text-4, css-ruby-1, css-rhythm-1, css-overflow-4 (WPT has parsing tests for them)
    "text-decoration-inset": (False, []),
    "text-decoration-skip-spaces": (True, []),
    "text-autospace-size": (True, []),
    "white-space-trim": (False, []),
    "wrap-inside": (False, []),
    "ruby-merge": (True, []),
    "block-step-size": (False, []),
    "block-step-insert": (False, []),
    "block-step-align": (False, []),
    "block-step-round": (False, []),
    "block-step": (False, ["block-step-size", "block-step-insert", "block-step-align", "block-step-round"]),
    "line-clamp": (False, ["max-lines", "block-ellipsis", "continue"]),
    # css-sizing-4
    "min-size": (False, ["min-width", "min-height"]),
    "max-size": (False, ["max-width", "max-height"]),
}

# appended after Blink's keywords, so Blink's ValueId ranges stay as they are
KEYWORDS = [
    "force-end",
    "ideograph-alpha",
    "ideograph-numeric",
    "run-in",
    "ruby-base",
    "snap",
    "ideographic-space",
    "discard",
    "insert",
    "punctuation",
    "trim-all",
    "discard-before",
    "discard-after",
    "discard-inner",
    "merge",
]


def blink_shaped():
    """The properties as entries shaped like css_properties.json5's"""
    return [{"name": n, "inherited": inh, "longhands": list(lh), "spec_only": True}
            for n, (inh, lh) in PROPERTIES.items()]

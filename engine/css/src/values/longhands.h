/* Property values: what each longhand accepts, and how shorthands spread onto longhands.
 *
 * parse_longhand takes one value of the property from the front of a stream (it may leave
 * more behind: shorthands call it on the same stream). parse_declaration is the whole
 * thing for a declaration: CSS-wide keywords, var(), shorthands, then the longhand grammar. */
#pragma once

#include "consume.h"
#include "../properties/properties.gen.h"

#include <cstddef>
#include <vector>

namespace veyra::css {

/* what a longhand got, and the shorthand it came from (Invalid when written directly) */
struct Longhand {
    PropertyId id = PropertyId::Invalid;
    PropertyId shorthand = PropertyId::Invalid;
    Value value;
};

struct PropertyInfo {
    PropertyId id = PropertyId::Invalid;
    bool inherited = false;
    bool is_shorthand = false;
    const PropertyId *longhands = nullptr; /* of a shorthand, in order */
    size_t n_longhands = 0;
};

const PropertyInfo &property_info(PropertyId id);

void add_longhand(std::vector<Longhand> &out, PropertyId id, PropertyId shorthand, Value value);

/* state that lives across the longhands of one shorthand */
struct LocalContext {
    bool unused = false;
};

Maybe parse_longhand(PropertyId id, Stream &s, const Context &ctx, LocalContext &local);

/* the longhands a declaration sets; false when its value is invalid for the property.
   `value` is the tokens after the colon, without a trailing !important. */
bool parse_declaration(PropertyId id, const Token *value, size_t count, const Context &ctx,
                       std::vector<Longhand> &out);

/* single items of list grammars, for the shorthands that layer them */
Maybe consume_easing(Stream &s, const Context &ctx);
Maybe consume_image_or_none(Stream &s, const Context &ctx);
Maybe consume_grid_line(Stream &s, const Context &ctx);
Maybe consume_line_names(Stream &s);
Maybe consume_track_size(Stream &s, const Context &ctx);
Maybe basic_shape_value(Stream &s, const Context &ctx); /* inset() circle() ellipse() polygon() path() rect() xywh() shape() */
Maybe position_value(Stream &s, const Context &ctx, bool allow_z); /* a <position> (and a z length for transform-origin) */

/* ParseOptions::check: drops declarations whose value isn't valid for the property */
bool check_declaration(void *ctx, PropertyId id, const Token *value, size_t count);

/* is there a grammar for this property yet (the rest accept nothing) */
bool longhand_supported(PropertyId id);
bool shorthand_supported(PropertyId id);

} // namespace veyra::css

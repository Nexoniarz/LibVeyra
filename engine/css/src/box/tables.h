/* Table fix-up (css-tables-3 3.3): see tables.cc */
#pragma once

#include "box.h"

#include <functional>

namespace aperture::css {

/* a new anonymous box of this kind and display, styled from parent (not yet inserted) */
using AnonymousFactory = std::function<Box *(Box *parent, ValueId display, BoxKind kind)>;

void fixup_tables(Box *root, const AnonymousFactory &make);

} // namespace aperture::css

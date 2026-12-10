# Using LibVeyra from Loguia (or any C host)

Loguia is C and ships as one generated header; LibVeyra is C++20. They meet at `veyra_c.h`
(`engine/css/include/veyra/veyra_c.h`), a plain C interface over the engine:

1. Describe your widget tree with a `veyra_dom`: parent / siblings / first child, a tag (the widget
   kind: `button`, `panel`...), an id, the class list and `VEYRA_*` state bits (hover, active, focus,
   checked, disabled). Elements are your own pointers.
2. `veyra_new`, `veyra_add_stylesheet` (a `.css` file's text), `veyra_set_viewport`, `veyra_restyle(root)`.
3. Read what you draw from: `veyra_get_color(el, "background-color", &rgba)`, `veyra_get_number(el,
   "padding-top", &px)`, `veyra_get_text` / `veyra_is_keyword` for the rest.
4. For transitions and animations call `veyra_set_time(ms)` before each restyle and keep redrawing while
   `veyra_animating()` is 1 (or, per element, `veyra_element_animating(el)`).

A host that styles widgets as it draws them, as Loguia does, restyles one element at a time with
`veyra_restyle_subtree(el)` (a new element, or the root, gets a full update) and can skip elements whose
place, classes and states did not change and that are not animating. `veyra_is_declared(el, name)` says
whether a rule (not the user-agent sheet) set a property, so the host keeps its own theme for the rest;
`veyra_set_user_agent_sheet(v, 0)` turns the HTML defaults off, `veyra_set_default_font_size` sets what
`medium` is, `veyra_set_reduced_motion` drives `prefers-reduced-motion`, and `veyra_forget(el)` drops a
widget that went away (its animations start again if it comes back).

5. To let the engine lay out and paint too, fill a `veyra_layout_host`: `first_node` / `next_node` over every
   node (text included), `is_text`, `text`, and `measure_text(text, len, font)` from your font stack (the
   `veyra_font` carries the computed family list, size, weight, italic and letter-spacing). `metrics`,
   `replaced_size` (images and other widgets you draw yourself), `image_size` and `image_alpha` are optional.
   `veyra_layout_document(v, &host, root, w, h)` restyles and lays out; `veyra_layout_box(l, el, &border,
   &content)` gives an element's geometry (hit testing, placing native widgets); `veyra_display_list(l, &items)`
   gives the drawing commands in painting order as plain `veyra_paint_item` structs (fills, borders, text with
   its font, decorations, images and gradients, clips, transforms, opacity, filters, blends, masks). Draw them
   in order; Push / Pop items nest. `veyra_layout_pages` does the same for print, page by page, and
   `veyra_layout_scroll` re-applies `position: sticky` for a scroll offset. A layout reads the engine's styles:
   free it and lay out again after a restyle.

`engine/css/tests/c_api_test.c` is a complete worked example of both (compiled as C99 with `-pedantic`).

What stays on Loguia's side: text shaping and font loading (behind `measure_text`), rasterizing the display
list, input and the window; or, if it keeps its own layout, turning computed values into its `lg_style`
fields. Loguia 0.24 does exactly this: its `modules/css.c` is now a bridge over `veyra_c.h` (a mirror tree of
`lg__css_node` elements, restyled as widgets draw and cached between frames), its own parser and cascade are
gone, and its `.css` is real CSS. Link the installed library: `find_package(LibVeyra)` and `veyra::css`, or
`pkg-config libveyra` (a shared build, `-DBUILD_SHARED_LIBS=ON`, lets Loguia pick up engine updates by
reinstalling `libveyra_css.so.0`; a static one needs the C++ runtime, which `pkg-config --static` and the CMake
target add). Loguia stays C99 and includes only `<veyra/veyra_c.h>`.
